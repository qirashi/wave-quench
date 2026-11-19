#include "audio/wem_format.h"

#include "audio/adpcm_encoder.h"
#include "audio/riff.h"

#include <wwiser/wem.h>

#include <stdexcept>

namespace wq::audio {
namespace {

// Format tags (vgmstream wwise.c).
constexpr std::uint16_t kPcm = 0x0001;
constexpr std::uint16_t kPcmExtensible = 0xFFFE;
constexpr std::uint16_t kImaAdpcm = 0x0002;
constexpr std::uint16_t kPtAdpcm = 0x8311;
constexpr std::uint16_t kVorbis = 0xFFFF;
constexpr std::uint16_t kOpus = 0x3040;

constexpr std::size_t kVorbisFmtSize = 0x42;  // 2012 and later: the only kind encoded
constexpr std::size_t kBlockAlign = 0x0C;
constexpr std::size_t kChannelConfig = 0x14;
constexpr int kMaxOpusChannels = 2;  // mapping family 0

bool adpcm_frames_fit(std::size_t block_align, int channels, std::size_t frame_size) {
    return block_align == frame_size * static_cast<std::size_t>(channels);
}

WemCodec codec_of(const wwiser::WemInfo& info, std::span<const std::uint8_t> fmt) {
    const std::size_t block_align = u16_at(fmt, kBlockAlign);
    const int channels = info.channels;
    switch (info.format_tag) {
        case kVorbis: return fmt.size() == kVorbisFmtSize ? WemCodec::Vorbis : WemCodec::Pcm;
        case kOpus: return channels <= kMaxOpusChannels ? WemCodec::Opus : WemCodec::Pcm;
        case kPtAdpcm:
            return block_align % static_cast<std::size_t>(channels) == 0 &&
                           ptadpcm_frame_samples(block_align / static_cast<std::size_t>(channels)) > 2
                       ? WemCodec::PtAdpcm
                       : WemCodec::Pcm;
        case kImaAdpcm:
            return adpcm_frames_fit(block_align, channels, kImaFrameSize) ? WemCodec::ImaAdpcm : WemCodec::Pcm;
        case kPcm:
        case kPcmExtensible:
        default: return WemCodec::Pcm;
    }
}

}  // namespace

std::vector<std::uint8_t> wem_fmt(std::span<const std::uint8_t> wem) {
    const auto fmt = riff_chunk(wem, "fmt ");
    if (!fmt || fmt->size() < 16) {
        throw std::runtime_error("the .wem has no \"fmt \"");
    }
    return {fmt->begin(), fmt->end()};
}

WemTarget replacement_target(std::span<const std::uint8_t> original) {
    const auto info = wwiser::read_wem_info(original);
    if (!info || info->channels == 0 || info->sample_rate == 0) {
        throw std::runtime_error("the original isn't a .wem");
    }
    if (info->big_endian) {
        throw std::runtime_error("a big-endian .wem (of a console) can't be replaced");
    }
    WemTarget target;
    target.codec = codec_of(*info, wem_fmt(original));
    target.channels = info->channels;
    target.sample_rate = target.codec == WemCodec::Opus ? kOpusSampleRate : static_cast<int>(info->sample_rate);
    return target;
}

std::uint32_t wem_channel_config(std::span<const std::uint8_t> fmt, int channels) {
    if (fmt.size() >= kChannelConfig + 4) {
        return u32_at(fmt, kChannelConfig);
    }
    // count, type (1: standard), speakers (front centre; front left and right)
    constexpr std::uint32_t kStandard = 1;
    switch (channels) {
        case 1: return (0x4u << 12) | (kStandard << 8) | 1u;
        case 2: return (0x3u << 12) | (kStandard << 8) | 2u;
        default: return static_cast<std::uint32_t>(channels);
    }
}

}  // namespace wq::audio
