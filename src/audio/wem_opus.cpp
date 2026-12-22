#include "audio/wem_opus.h"

#include "audio/bits.h"
#include "audio/ogg_stream.h"
#include "audio/riff.h"
#include "audio/wem_analysis.h"
#include "audio/wem_chunks.h"
#include "audio/wem_format.h"

#include <wwiser/wem.h>

#include <opus.h>

#include <algorithm>
#include <format>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace wq::audio {
namespace {

constexpr std::uint16_t kOpusTag = 0x3040;
constexpr std::uint16_t kFmtExtraSize = 0x10;
constexpr int kSerial = 0;
constexpr int kPacketFrames = 960;   // 20 ms
constexpr int kPacketsPerPage = 50;  // a page a second
constexpr std::size_t kMaxPacketBytes = 4000;
constexpr int kComplexity = 10;
// Per channel: the range of libopus, and what a .wem without a byte rate gets.
constexpr opus_int32 kMinBitrate = 6000;
constexpr opus_int32 kMaxBitrate = 256000;
constexpr opus_int32 kUsualBitrate = 40000;  // mono speech of the games is 32-42 kbps
constexpr std::string_view kVendor = "Wwise";

struct EncoderDeleter {
    void operator()(OpusEncoder* encoder) const noexcept { opus_encoder_destroy(encoder); }
};
using Encoder = std::unique_ptr<OpusEncoder, EncoderDeleter>;

void check(int result, std::string_view what) {
    if (result < 0) {
        throw std::runtime_error(std::format("libopus: {}: {}", what, opus_strerror(result)));
    }
}

Encoder make_encoder(int channels, opus_int32 bitrate) {
    int error = OPUS_OK;
    Encoder encoder(opus_encoder_create(kOpusSampleRate, channels, OPUS_APPLICATION_AUDIO, &error));
    check(error, "the encoder doesn't start");
    check(opus_encoder_ctl(encoder.get(), OPUS_SET_BITRATE(bitrate)), "bitrate");
    check(opus_encoder_ctl(encoder.get(), OPUS_SET_VBR(1)), "VBR");
    check(opus_encoder_ctl(encoder.get(), OPUS_SET_COMPLEXITY(kComplexity)), "complexity");
    return encoder;
}

// The frames the decoder drops at the start: the encoder's look-ahead.
int pre_skip(OpusEncoder* encoder) {
    opus_int32 lookahead = 0;
    check(opus_encoder_ctl(encoder, OPUS_GET_LOOKAHEAD(&lookahead)), "look-ahead");
    return lookahead;
}

// The original's data per second; a little of it is Ogg pages.
opus_int32 bitrate_of(std::span<const std::uint8_t> original, int channels) {
    const auto info = wwiser::read_wem_info(original);
    const std::int64_t bits = info ? static_cast<std::int64_t>(info->bytes_per_second) * 8 : 0;
    if (bits <= 0) {
        return kUsualBitrate * channels;
    }
    return static_cast<opus_int32>(std::clamp<std::int64_t>(bits, kMinBitrate * channels, kMaxBitrate * channels));
}

std::vector<std::uint8_t> head_packet(int channels, int skip) {
    std::vector<std::uint8_t> head;
    ByteWriter out(head);
    for (const char c : std::string_view("OpusHead")) {
        out.u8(static_cast<std::uint8_t>(c));
    }
    out.u8(1);  // version
    out.u8(static_cast<std::uint32_t>(channels));
    out.u16(static_cast<std::uint32_t>(skip));
    out.u32(kOpusSampleRate);  // of the input
    out.u16(0);                // gain
    out.u8(0);                 // mapping family: mono or stereo
    return head;
}

std::vector<std::uint8_t> tags_packet() {
    std::vector<std::uint8_t> tags;
    ByteWriter out(tags);
    for (const char c : std::string_view("OpusTags")) {
        out.u8(static_cast<std::uint8_t>(c));
    }
    out.u32(static_cast<std::uint32_t>(kVendor.size()));
    for (const char c : kVendor) {
        out.u8(static_cast<std::uint8_t>(c));
    }
    out.u32(0);  // comments
    return tags;
}

struct OggOpus {
    std::vector<std::uint8_t> data;
    std::size_t last_page = 0;
};

// The sound from frame `first`, silence past the end.
void packet_input(const Pcm& pcm, std::int64_t first, std::vector<float>& input) {
    std::ranges::fill(input, 0.0f);
    const auto channels = static_cast<std::size_t>(pcm.channels);
    const auto begin = static_cast<std::size_t>(first) * channels;
    if (begin < pcm.samples.size()) {
        const auto count = std::min(input.size(), pcm.samples.size() - begin);
        std::copy_n(pcm.samples.begin() + static_cast<std::ptrdiff_t>(begin), count, input.begin());
    }
}

// The headers alone on their pages, then the packets a page a second. The
// granule counts the pre-skip too; the last one ends the sound.
OggOpus ogg_opus(const Pcm& pcm, OpusEncoder* encoder, int skip) {
    OggStream stream(kSerial);
    OggOpus out;
    stream.add(head_packet(pcm.channels, skip), 0, true, false);
    stream.pages_to(out.data, true);
    stream.add(tags_packet(), 0, false, false);
    stream.pages_to(out.data, true);

    const std::int64_t total = skip + static_cast<std::int64_t>(pcm.frames());
    const std::int64_t packets = std::max<std::int64_t>(1, (total + kPacketFrames - 1) / kPacketFrames);
    std::vector<float> input(static_cast<std::size_t>(kPacketFrames * pcm.channels));
    std::vector<std::uint8_t> packet(kMaxPacketBytes);
    for (std::int64_t i = 0; i < packets; ++i) {
        packet_input(pcm, i * kPacketFrames, input);
        const opus_int32 size = opus_encode_float(encoder, input.data(), kPacketFrames, packet.data(),
                                                  static_cast<opus_int32>(packet.size()));
        check(size, "encoding");
        const bool last = i + 1 == packets;
        stream.add({packet.data(), static_cast<std::size_t>(size)}, std::min((i + 1) * kPacketFrames, total), false,
                   last);
        if ((i + 1) % kPacketsPerPage == 0 || last) {
            if (const auto page = stream.pages_to(out.data, true)) {
                out.last_page = *page;
            }
        }
    }
    return out;
}

std::vector<std::uint8_t> opus_fmt(const OggOpus& ogg, const Pcm& pcm, std::uint32_t channel_config, int skip) {
    const auto frames = static_cast<std::uint32_t>(pcm.frames());
    const auto per_second =
        frames != 0 ? static_cast<std::uint64_t>(ogg.data.size()) * kOpusSampleRate / frames : std::uint64_t{0};
    std::vector<std::uint8_t> fmt;
    ByteWriter out(fmt);
    out.u16(kOpusTag);
    out.u16(static_cast<std::uint32_t>(pcm.channels));
    out.u32(kOpusSampleRate);
    out.u32(static_cast<std::uint32_t>(std::min<std::uint64_t>(per_second, std::numeric_limits<std::uint32_t>::max())));
    out.u16(0);  // block size
    out.u16(0);  // bits
    out.u16(kFmtExtraSize);
    out.u16(0);
    out.u32(channel_config);
    out.u32(frames);
    out.u32(static_cast<std::uint32_t>(ogg.last_page));
    out.u32(frames + static_cast<std::uint32_t>(skip));
    return fmt;
}

}  // namespace

std::vector<std::uint8_t> encode_opus_like(std::span<const std::uint8_t> original_wem, const Pcm& pcm) {
    if (pcm.sample_rate != kOpusSampleRate || pcm.channels < 1 || pcm.channels > 2) {
        throw std::invalid_argument("an Opus .wem is made from mono or stereo sound at 48 kHz");
    }
    if (pcm.frames() > std::numeric_limits<std::uint32_t>::max() - kPacketFrames * 2) {
        throw std::runtime_error("the sound is too long for a .wem");
    }
    const auto encoder = make_encoder(pcm.channels, bitrate_of(original_wem, pcm.channels));
    const int skip = pre_skip(encoder.get());
    const OggOpus ogg = ogg_opus(pcm, encoder.get(), skip);
    const auto fmt = opus_fmt(ogg, pcm, wem_channel_config(wem_fmt(original_wem), pcm.channels), skip);
    const auto akd = akd_chunk_for(original_wem, pcm);
    return riff_wave(
        wem_chunks({fmt, loop_within(pcm.loop, pcm.frames()), pcm.markers, kOpusSampleRate, pcm.frames(), akd}),
        ogg.data);
}

}  // namespace wq::audio
