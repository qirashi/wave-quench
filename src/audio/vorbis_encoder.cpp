#include "audio/vorbis_encoder.h"

#include <vorbis/vorbisenc.h>

#include <algorithm>
#include <stdexcept>
#include <string>

namespace wq::audio {
namespace {

constexpr int kChunkFrames = 1024;

std::vector<std::uint8_t> packet_bytes(const ogg_packet& packet) {
    return {packet.packet, packet.packet + packet.bytes};
}

}  // namespace

// Cleared in reverse, as far as it was set up.
struct VorbisEncoder::State {
    vorbis_info info{};
    vorbis_comment comment{};
    vorbis_dsp_state dsp{};
    vorbis_block block{};
    bool comment_ready = false;
    bool dsp_ready = false;
    bool block_ready = false;

    State() { vorbis_info_init(&info); }
    ~State() {
        if (block_ready) {
            vorbis_block_clear(&block);
        }
        if (dsp_ready) {
            vorbis_dsp_clear(&dsp);
        }
        if (comment_ready) {
            vorbis_comment_clear(&comment);
        }
        vorbis_info_clear(&info);
    }
    State(const State&) = delete;
    State& operator=(const State&) = delete;
};

VorbisEncoder::VorbisEncoder(int channels, int sample_rate, float quality, bool coupling)
    : state_(std::make_unique<State>()) {
    int coupling_enabled = 0;
    if (vorbis_encode_setup_vbr(&state_->info, channels, sample_rate, quality) != 0 ||
        (!coupling && vorbis_encode_ctl(&state_->info, OV_ECTL_COUPLING_SET, &coupling_enabled) != 0) ||
        vorbis_encode_setup_init(&state_->info) != 0) {
        throw std::runtime_error("aoTuV doesn't encode " + std::to_string(channels) + " channels at " +
                                 std::to_string(sample_rate) + " Hz");
    }
    vorbis_comment_init(&state_->comment);
    state_->comment_ready = true;
    if (vorbis_analysis_init(&state_->dsp, &state_->info) != 0) {
        throw std::runtime_error("aoTuV: the encoder doesn't start");
    }
    state_->dsp_ready = true;
    vorbis_block_init(&state_->dsp, &state_->block);
    state_->block_ready = true;

    ogg_packet identification{};
    ogg_packet comment{};
    ogg_packet setup{};
    if (vorbis_analysis_headerout(&state_->dsp, &state_->comment, &identification, &comment, &setup) != 0) {
        throw std::runtime_error("aoTuV: no headers");
    }
    headers_ = {packet_bytes(identification), packet_bytes(comment), packet_bytes(setup)};
}

VorbisEncoder::~VorbisEncoder() = default;

long VorbisEncoder::block_size(int index) const {
    return vorbis_info_blocksize(&state_->info, index);
}

std::vector<VorbisPacket> VorbisEncoder::encode(const Pcm& pcm, bool xiph_channel_order) {
    if (pcm.channels != state_->info.channels) {
        throw std::invalid_argument("the sound has other channels than the encoder");
    }
    static constexpr int kMap3[] = {0, 2, 1};
    static constexpr int kMap5[] = {0, 2, 1, 3, 4};
    static constexpr int kMap6[] = {0, 2, 1, 4, 5, 3};
    static constexpr int kMap7[] = {0, 2, 1, 5, 6, 4, 3};
    static constexpr int kMap8[] = {0, 2, 1, 6, 7, 4, 5, 3};
    const int* wav_order = nullptr;
    if (xiph_channel_order) {
        switch (pcm.channels) {
            case 3: wav_order = kMap3; break;
            case 5: wav_order = kMap5; break;
            case 6: wav_order = kMap6; break;
            case 7: wav_order = kMap7; break;
            case 8: wav_order = kMap8; break;
            default: break;
        }
    }
    std::vector<VorbisPacket> packets;
    const auto channels = static_cast<std::size_t>(pcm.channels);
    for (std::size_t frame = 0; frame < pcm.frames(); frame += kChunkFrames) {
        const auto count = std::min<std::size_t>(kChunkFrames, pcm.frames() - frame);
        float** buffer = vorbis_analysis_buffer(&state_->dsp, static_cast<int>(count));
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t c = 0; c < channels; ++c) {
                const std::size_t src = wav_order ? static_cast<std::size_t>(wav_order[c]) : c;
                buffer[c][i] = pcm.samples[(frame + i) * channels + src];
            }
        }
        vorbis_analysis_wrote(&state_->dsp, static_cast<int>(count));
        drain(packets);
    }
    vorbis_analysis_wrote(&state_->dsp, 0);
    drain(packets);
    return packets;
}

void VorbisEncoder::drain(std::vector<VorbisPacket>& packets) {
    while (vorbis_analysis_blockout(&state_->dsp, &state_->block) == 1) {
        vorbis_analysis(&state_->block, nullptr);
        vorbis_bitrate_addblock(&state_->block);
        ogg_packet packet{};
        while (vorbis_bitrate_flushpacket(&state_->dsp, &packet) == 1) {
            packets.push_back({packet_bytes(packet), vorbis_packet_blocksize(&state_->info, &packet),
                               packet.granulepos, packet.e_o_s != 0});
        }
    }
}

}  // namespace wq::audio
