#include "audio/wem_pcm.h"

#include "audio/adpcm_encoder.h"
#include "audio/bits.h"
#include "audio/riff.h"
#include "audio/wem_analysis.h"
#include "audio/wem_chunks.h"
#include "audio/wem_format.h"

#include <wwiser/wem.h>

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>

namespace wq::audio {
namespace {

constexpr std::uint16_t kPcm = 0x0001;
constexpr std::uint16_t kPcmExtensible = 0xFFFE;
constexpr std::uint16_t kPtAdpcm = 0x8311;
constexpr std::uint16_t kImaAdpcm = 0x0002;
constexpr std::uint16_t kExtraSize = 6;  // the samples per block and the channel config
constexpr int kBits = 16;

// Offsets in "fmt ".
constexpr std::size_t kBytesPerSecond = 0x08;
constexpr std::size_t kBlockAlign = 0x0C;
constexpr std::size_t kBitsPerSample = 0x0E;

void set_u16(std::vector<std::uint8_t>& fmt, std::size_t offset, std::uint32_t value) {
    fmt[offset] = static_cast<std::uint8_t>(value);
    fmt[offset + 1] = static_cast<std::uint8_t>(value >> 8);
}

void set_u32(std::vector<std::uint8_t>& fmt, std::size_t offset, std::uint32_t value) {
    set_u16(fmt, offset, value & 0xFFFF);
    set_u16(fmt, offset + 2, value >> 16);
}

constexpr std::array<std::uint8_t, 16> kPcmSubtypeGuid{0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                                                       0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};

std::vector<std::uint8_t> pcm_fmt(std::span<const std::uint8_t> original, const Pcm& pcm) {
    const auto block_align = static_cast<std::uint32_t>(pcm.channels * kBits / 8);
    const auto info = wwiser::read_wem_info(original);
    const auto original_fmt = wem_fmt(original);
    if (info && (info->format_tag == kPcm || info->format_tag == kPcmExtensible)) {
        auto fmt = original_fmt;
        const auto bytes_per_second = static_cast<std::uint64_t>(pcm.sample_rate) * block_align;
        set_u32(fmt, kBytesPerSecond,
                static_cast<std::uint32_t>(
                    std::min<std::uint64_t>(bytes_per_second, std::numeric_limits<std::uint32_t>::max())));
        set_u16(fmt, kBlockAlign, block_align);
        set_u16(fmt, kBitsPerSample, kBits);
        if (info->format_tag == kPcmExtensible) {
            if (fmt.size() >= 0x28) {
                set_u16(fmt, 0x12, kBits);
                std::copy(kPcmSubtypeGuid.begin(), kPcmSubtypeGuid.end(), fmt.begin() + 0x18);
            } else if (fmt.size() >= 0x14 && u16_at(fmt, 0x12) != 0) {
                set_u16(fmt, 0x12, kBits);
            }
        }
        return fmt;
    }
    std::vector<std::uint8_t> fmt;
    ByteWriter out(fmt);
    out.u16(kPcmExtensible);
    out.u16(static_cast<std::uint32_t>(pcm.channels));
    out.u32(static_cast<std::uint32_t>(pcm.sample_rate));
    out.u32(static_cast<std::uint32_t>(pcm.sample_rate) * block_align);
    out.u16(block_align);
    out.u16(kBits);
    out.u16(kExtraSize);
    out.u16(0);
    out.u32(wem_channel_config(original_fmt, pcm.channels));
    return fmt;
}

std::vector<std::uint8_t> pcm_data(const Pcm& pcm) {
    std::vector<std::uint8_t> data;
    data.reserve(pcm.samples.size() * 2);
    ByteWriter out(data);
    for (const auto value : integer_samples(pcm, kBits)) {
        out.u16(static_cast<std::uint16_t>(value));
    }
    return data;
}

std::vector<std::uint8_t> wem_of(std::span<const std::uint8_t> fmt, const Pcm& pcm, std::size_t frames,
                                 std::span<const std::uint8_t> data, std::span<const std::uint8_t> akd = {}) {
    return riff_wave(wem_chunks({fmt, loop_within(pcm.loop, pcm.frames()), pcm.markers, pcm.sample_rate, frames, akd}),
                     data);
}

}  // namespace

std::vector<std::uint8_t> encode_pcm_like(std::span<const std::uint8_t> original_wem, const Pcm& pcm) {
    const auto fmt = pcm_fmt(original_wem, pcm);
    const auto akd = akd_chunk_for(original_wem, pcm);
    return wem_of(fmt, pcm, pcm.frames(), pcm_data(pcm), akd);
}

std::vector<std::uint8_t> encode_adpcm_like(std::span<const std::uint8_t> original_wem, const Pcm& pcm) {
    const auto fmt = wem_fmt(original_wem);
    if (pcm.channels <= 0) {
        throw std::invalid_argument("ADPCM needs at least one channel");
    }
    const auto ch = static_cast<std::size_t>(pcm.channels);
    const std::size_t block_align = u16_at(fmt, kBlockAlign);
    if (block_align == 0 || block_align % ch != 0) {
        throw std::runtime_error("the original has an unsupported ADPCM block size");
    }
    const std::size_t frame_size = block_align / ch;
    const std::uint16_t tag = u16_at(fmt, 0);
    std::vector<std::uint8_t> data;
    std::size_t frames_per_block = 0;
    if (tag == kPtAdpcm) {
        frames_per_block = ptadpcm_frame_samples(frame_size);
        if (frames_per_block <= 2) {
            throw std::runtime_error("the original has an unsupported PTADPCM block size");
        }
        data = encode_ptadpcm(pcm, frame_size);
    } else if (tag == kImaAdpcm) {
        if (frame_size != kImaFrameSize) {
            throw std::runtime_error("the original has an unsupported IMA ADPCM block size");
        }
        data = encode_wwise_ima(pcm);
        frames_per_block = kImaFrameSamples;
    } else {
        throw std::runtime_error("the original isn't an ADPCM .wem");
    }
    const std::size_t blocks = data.size() / block_align;
    const auto akd = akd_chunk_for(original_wem, pcm);
    return wem_of(fmt, pcm, blocks * frames_per_block, data, akd);
}

}  // namespace wq::audio
