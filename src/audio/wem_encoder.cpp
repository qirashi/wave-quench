#include "audio/wem_encoder.hpp"

#include "audio/bits.hpp"
#include "audio/decoder.hpp"
#include "audio/wem_vorbis.hpp"
#include "audio/wwise_setup.hpp"

#include <vorbis/vorbisenc.h>

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace wwtools::audio {
namespace {

// The game's sounds use 0.7; the others are tried if it doesn't give the setup.
constexpr std::array kQualities{0.7f, 0.6f, 0.8f, 0.5f, 0.9f, 0.4f, 1.0f, 0.3f, 0.2f, 0.1f, 0.0f};
constexpr int kChunkFrames = 1024;

struct StandardPacket {
    std::vector<std::uint8_t> bytes;
    long block_size = 0;
};

// aoTuV's encoder for one sound, from its headers to the last packet.
class VorbisEncoder {
public:
    VorbisEncoder(int channels, int sample_rate, float quality) {
        if (vorbis_encode_init_vbr(&state_.info, channels, sample_rate, quality) != 0) {
            throw std::runtime_error("aoTuV doesn't encode " + std::to_string(channels) + " channels at " +
                                     std::to_string(sample_rate) + " Hz");
        }
        vorbis_comment_init(&state_.comment);
        state_.comment_ready = true;
        if (vorbis_analysis_init(&state_.dsp, &state_.info) != 0) {
            throw std::runtime_error("aoTuV: the encoder doesn't start");
        }
        state_.dsp_ready = true;
        vorbis_block_init(&state_.dsp, &state_.block);
        state_.block_ready = true;

        ogg_packet identification{};
        ogg_packet comment{};
        ogg_packet setup{};
        if (vorbis_analysis_headerout(&state_.dsp, &state_.comment, &identification, &comment, &setup) != 0) {
            throw std::runtime_error("aoTuV: no headers");
        }
        setup_.assign(setup.packet, setup.packet + setup.bytes);
    }

    const std::vector<std::uint8_t>& setup_packet() const noexcept { return setup_; }
    long block_size(int index) { return vorbis_info_blocksize(&state_.info, index); }

    std::vector<StandardPacket> encode(const Pcm& pcm) {
        std::vector<StandardPacket> packets;
        const auto channels = static_cast<std::size_t>(pcm.channels);
        for (std::size_t frame = 0; frame < pcm.frames(); frame += kChunkFrames) {
            const auto count = std::min<std::size_t>(kChunkFrames, pcm.frames() - frame);
            float** buffer = vorbis_analysis_buffer(&state_.dsp, static_cast<int>(count));
            for (std::size_t i = 0; i < count; ++i) {
                for (std::size_t c = 0; c < channels; ++c) {
                    buffer[c][i] = pcm.samples[(frame + i) * channels + c];
                }
            }
            vorbis_analysis_wrote(&state_.dsp, static_cast<int>(count));
            drain(packets);
        }
        vorbis_analysis_wrote(&state_.dsp, 0);
        drain(packets);
        return packets;
    }

private:
    void drain(std::vector<StandardPacket>& packets) {
        while (vorbis_analysis_blockout(&state_.dsp, &state_.block) == 1) {
            vorbis_analysis(&state_.block, nullptr);
            vorbis_bitrate_addblock(&state_.block);
            ogg_packet packet{};
            while (vorbis_bitrate_flushpacket(&state_.dsp, &packet) == 1) {
                packets.push_back({std::vector<std::uint8_t>(packet.packet, packet.packet + packet.bytes),
                                   vorbis_packet_blocksize(&state_.info, &packet)});
            }
        }
    }

    // Cleared in reverse, as far as it was set up.
    struct State {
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

    State state_;
    std::vector<std::uint8_t> setup_;
};

std::uint8_t block_exponent(long size) {
    return static_cast<std::uint8_t>(bit_length(static_cast<std::uint32_t>(size)) - 1);
}

// The setup of aoTuV at that quality, if it's the original's.
std::optional<WwiseSetup> setup_at(const WemVorbisFormat& format, VorbisEncoder& encoder) {
    if (block_exponent(encoder.block_size(0)) != format.small_block ||
        block_exponent(encoder.block_size(1)) != format.large_block) {
        return std::nullopt;
    }
    try {
        auto setup = to_wwise_setup(encoder.setup_packet(), format.channels);
        if (setup.bytes == format.setup) {
            return setup;
        }
    } catch (const std::runtime_error&) {
        // a codebook Wwise doesn't have: another quality
    }
    return std::nullopt;
}

// Without the packet type bit and, in a long block, the window flags of its
// neighbours: Wwise finds them from the modes of the packets around.
WemVorbisPacket to_wwise_packet(const StandardPacket& packet, const WwiseSetup& setup) {
    BitReader in(packet.bytes);
    if (in.get(1) != 0) {
        throw std::runtime_error("aoTuV gave a packet that isn't audio");
    }
    const auto mode = in.get(setup.mode_bits);
    if (mode >= setup.long_modes.size()) {
        throw std::runtime_error("aoTuV gave a packet of an unknown mode");
    }
    const bool long_block = setup.long_modes[mode];
    if (long_block) {
        in.get(2);
    }
    BitWriter out;
    out.put(setup.mode_bits, mode);
    while (in.position() < in.size()) {
        const auto bits = static_cast<int>(std::min<std::size_t>(32, in.size() - in.position()));
        out.put(bits, in.get(bits));
    }
    return {out.take(), long_block};
}

// Fewer channels first: less to resample.
Pcm to_format(const Pcm& pcm, int channels, int sample_rate) {
    if (channels < pcm.channels) {
        return resampled(with_channels(pcm, channels), sample_rate);
    }
    return with_channels(resampled(pcm, sample_rate), channels);
}

}  // namespace

std::vector<std::uint8_t> encode_like(std::span<const std::uint8_t> original_wem, const Pcm& pcm) {
    const WemVorbisFormat format = read_wem_vorbis_format(original_wem);
    if (pcm.channels != format.channels || pcm.sample_rate != format.sample_rate) {
        throw std::invalid_argument("the sound must have the channels and the sample rate of the original");
    }
    if (pcm.frames() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("the sound is too long for a .wem");
    }
    for (const float quality : kQualities) {
        VorbisEncoder encoder(format.channels, format.sample_rate, quality);
        const auto setup = setup_at(format, encoder);
        if (!setup) {
            continue;
        }
        std::vector<WemVorbisPacket> packets;
        for (const auto& packet : encoder.encode(pcm)) {
            packets.push_back(to_wwise_packet(packet, *setup));
        }
        return write_wem_vorbis(format, packets, static_cast<std::uint32_t>(pcm.frames()));
    }
    throw std::runtime_error("aoTuV doesn't give the Vorbis setup of the original at any quality");
}

std::vector<std::uint8_t> convert_like(std::span<const std::uint8_t> original_wem, std::vector<std::uint8_t> sound,
                                       const std::string& name) {
    const WemVorbisFormat format = read_wem_vorbis_format(original_wem);
    Decoder decoder(std::move(sound), name);
    const Pcm pcm = decode_all(decoder);
    return encode_like(original_wem, to_format(pcm, format.channels, format.sample_rate));
}

}  // namespace wwtools::audio
