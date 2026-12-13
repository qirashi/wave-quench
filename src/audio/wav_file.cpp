#include "audio/wav_file.h"

#include "audio/bits.h"
#include "audio/riff.h"
#include "audio/riff_loop.h"
#include "audio/riff_markers.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace wq::audio {
namespace {

constexpr std::uint16_t kFormatPcm = 1;
constexpr std::uint16_t kFormatFloat = 3;
constexpr std::uint16_t kFormatExtensible = 0xFFFE;

// The GUID tail of KSDATAFORMAT_SUBTYPE_PCM / _IEEE_FLOAT after the format tag.
constexpr std::array<std::uint8_t, 14> kSubtypeTail{0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80,
                                                    0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
constexpr std::array<std::uint8_t, 14> kBFormatTail{0x00, 0x00, 0x21, 0x07, 0xD3, 0x11, 0x86,
                                                    0x44, 0xC8, 0xC1, 0xCA, 0x00, 0x00, 0x00};

void convert_fuma(std::span<const float> input, std::span<float> output, int channels, bool to_fuma) {
    // FuMa WAV stores WXYZ, RSTUV, KLMNOPQ with MaxN normalization.
    constexpr std::array acn{0, 3, 1, 2, 6, 7, 5, 8, 4, 12, 13, 11, 14, 10, 15, 9};
    const float order2 = std::sqrt(4.0f / 3.0f);
    const float order3m1 = std::sqrt(45.0f / 32.0f);
    const float order3m2 = 3.0f / std::sqrt(5.0f);
    const float order3m3 = std::sqrt(8.0f / 5.0f);
    const std::array gain{std::sqrt(0.5f), 1.0f, 1.0f,     1.0f,     1.0f,     order2,   order2,   order2,
                          order2,          1.0f, order3m1, order3m1, order3m2, order3m2, order3m3, order3m3};

    for (std::size_t offset = 0; offset < input.size(); offset += channels) {
        for (int c = 0; c < channels; ++c) {
            if (to_fuma) {
                output[offset + c] = input[offset + acn[c]] * gain[c];
            } else {
                output[offset + acn[c]] = input[offset + c] / gain[c];
            }
        }
    }
}

Pcm fuma_samples(const Pcm& pcm) {
    Pcm out{pcm.channels, pcm.sample_rate, std::vector<float>(pcm.samples.size())};
    convert_fuma(pcm.samples, out.samples, pcm.channels, true);
    return out;
}

// Speakers of 1 to 8 channels as Windows lays them out (mono is the centre).
constexpr std::array<std::uint32_t, 9> kChannelMasks{0, 0x4, 0x3, 0x7, 0x33, 0x37, 0x3F, 0x13F, 0x63F};

int bytes_per_sample(WavSample sample) {
    switch (sample) {
        case WavSample::Pcm16: return 2;
        case WavSample::Pcm24: return 3;
        case WavSample::Float32: return 4;
    }
    return 0;
}

std::vector<std::uint8_t> sample_data(const Pcm& pcm, WavSample sample) {
    std::vector<std::uint8_t> data;
    data.reserve(pcm.samples.size() * static_cast<std::size_t>(bytes_per_sample(sample)));
    ByteWriter out(data);
    switch (sample) {
        case WavSample::Pcm16:
            for (const auto value : integer_samples(pcm, 16)) {
                out.u16(static_cast<std::uint16_t>(value));
            }
            break;
        case WavSample::Pcm24:
            for (const auto value : integer_samples(pcm, 24)) {
                out.u24(static_cast<std::uint32_t>(value));
            }
            break;
        case WavSample::Float32:
            for (const float value : pcm.samples) {
                out.u32(std::bit_cast<std::uint32_t>(value));
            }
            break;
    }
    return data;
}

void write_format(ByteWriter& out, const Pcm& pcm, WavSample sample) {
    const auto channels = static_cast<std::uint16_t>(pcm.channels);
    const auto rate = static_cast<std::uint32_t>(pcm.sample_rate);
    const auto width = static_cast<std::uint16_t>(bytes_per_sample(sample));
    const std::uint16_t tag = sample == WavSample::Float32 ? kFormatFloat : kFormatPcm;
    const bool extensible = pcm.ambisonic || pcm.channels > 2 || pcm.channel_mask.has_value();

    out.tag("fmt ");
    out.u32(extensible ? 40 : (tag == kFormatPcm ? 16 : 18));
    out.u16(extensible ? kFormatExtensible : tag);
    out.u16(channels);
    out.u32(rate);
    out.u32(rate * channels * width);
    out.u16(static_cast<std::uint16_t>(channels * width));
    out.u16(static_cast<std::uint16_t>(width * 8));
    if (extensible) {
        out.u16(22);
        out.u16(static_cast<std::uint16_t>(width * 8));
        out.u32(pcm.ambisonic
                    ? 0
                    : pcm.channel_mask.value_or(
                          pcm.channels < static_cast<int>(kChannelMasks.size()) ? kChannelMasks[pcm.channels] : 0));
        out.u16(tag);
        out.raw(pcm.ambisonic ? kBFormatTail : kSubtypeTail);
    } else if (tag != kFormatPcm) {
        out.u16(0);
    }
}

}  // namespace

WavChannels prepare_wav_decode(std::span<std::uint8_t> file) {
    const auto fmt = riff_chunk(file, "fmt ");
    if (!fmt || fmt->size() < 40 || u16_at(*fmt, 0) != kFormatExtensible || u16_at(*fmt, 16) < 22) {
        return {};
    }
    const auto tag = u16_at(*fmt, 24);
    if (tag != kFormatPcm && tag != kFormatFloat) {
        return {};
    }
    const auto subtype = fmt->subspan(26, kSubtypeTail.size());
    const auto mask = u32_at(*fmt, 20);
    const auto channels = u16_at(*fmt, 2);
    const bool standard = std::ranges::equal(subtype, kSubtypeTail) && (mask == 0 || std::popcount(mask) == channels);
    const bool fuma = std::ranges::equal(subtype, kBFormatTail) && mask == 0 && full_ambisonic_order(channels);
    const auto bits = u16_at(*fmt, 14);
    if (u16_at(*fmt, 18) == bits && (fuma || (standard && tag == kFormatFloat))) {
        // vgmstream accepts the legacy tags for these sample encodings.
        auto* format = file.data() + (fmt->data() - file.data());
        format[0] = static_cast<std::uint8_t>(tag);
        format[1] = 0;
        format[16] = format[17] = 0;
    }
    return {standard ? std::optional(mask) : std::nullopt, fuma};
}

void unpack_fuma(Pcm& pcm) {
    if (!full_ambisonic_order(pcm.channels) || pcm.samples.size() % pcm.channels != 0) {
        throw std::invalid_argument("invalid Ambisonic WAV frames");
    }
    const auto fuma = std::move(pcm.samples);
    pcm.samples.resize(fuma.size());
    convert_fuma(fuma, pcm.samples, pcm.channels, false);
    pcm.ambisonic = true;
}

std::vector<std::uint8_t> wav_file(const Pcm& pcm, WavSample sample) {
    if (pcm.channels <= 0 || pcm.channels > 0xFFFF || pcm.sample_rate <= 0) {
        throw std::invalid_argument("a WAV file needs channels and a sample rate");
    }
    if (pcm.ambisonic && !full_ambisonic_order(pcm.channels)) {
        throw std::invalid_argument("Ambisonic WAV needs 1, 4, 9 or 16 channels");
    }
    const auto width = static_cast<std::size_t>(bytes_per_sample(sample));
    const std::size_t block_align = pcm.channels * width;
    constexpr auto max_chunk_size = std::numeric_limits<std::uint32_t>::max();
    if (block_align == 0 || block_align > std::numeric_limits<std::uint16_t>::max() ||
        static_cast<std::uint32_t>(pcm.sample_rate) > max_chunk_size / block_align ||
        pcm.samples.size() % pcm.channels != 0 ||
        (pcm.channel_mask && *pcm.channel_mask != 0 && std::popcount(*pcm.channel_mask) != pcm.channels)) {
        throw std::invalid_argument("invalid WAV frame or speaker mask");
    }
    if (pcm.samples.size() > max_chunk_size / width) {
        throw std::runtime_error("the sound is too long for a WAV file");
    }
    const auto data = pcm.ambisonic ? sample_data(fuma_samples(pcm), sample) : sample_data(pcm, sample);

    std::vector<std::uint8_t> chunks;
    ByteWriter out(chunks);
    write_format(out, pcm, sample);
    if (sample == WavSample::Float32) {
        // Required for formats other than integer PCM.
        out.tag("fact");
        out.u32(4);
        out.u32(static_cast<std::uint32_t>(pcm.frames()));
    }
    if (const auto loop = loop_within(pcm.loop, pcm.frames())) {
        out.raw(smpl_chunk(*loop, wav_sample_period(pcm.sample_rate)));
    }
    out.raw(marker_chunks(markers_within(pcm.markers, pcm.frames()), CueStyle::Wav));
    out.tag("data");
    out.u32(static_cast<std::uint32_t>(data.size()));

    std::vector<std::uint8_t> file;
    const std::size_t pad = data.size() % 2;
    const std::uint64_t riff_size = 4ull + chunks.size() + data.size() + pad;
    if (riff_size > max_chunk_size) {
        throw std::runtime_error("the sound is too long for a WAV file");
    }
    file.reserve(static_cast<std::size_t>(8 + riff_size));
    ByteWriter head(file);
    head.tag("RIFF");
    head.u32(static_cast<std::uint32_t>(riff_size));
    head.tag("WAVE");
    head.raw(chunks);
    head.raw(data);
    if (pad != 0) {
        head.u8(0);
    }
    return file;
}

}  // namespace wq::audio
