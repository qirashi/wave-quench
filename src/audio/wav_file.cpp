#include "audio/wav_file.h"

#include "audio/bits.h"
#include "audio/riff_loop.h"
#include "audio/riff_markers.h"

#include <array>
#include <bit>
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
    const bool extensible = pcm.channels > 2;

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
        out.u32(pcm.channels < static_cast<int>(kChannelMasks.size()) ? kChannelMasks[pcm.channels] : 0);
        out.u16(tag);
        out.raw(kSubtypeTail);
    } else if (tag != kFormatPcm) {
        out.u16(0);
    }
}

}  // namespace

std::vector<std::uint8_t> wav_file(const Pcm& pcm, WavSample sample) {
    if (pcm.channels <= 0 || pcm.channels > 0xFFFF || pcm.sample_rate <= 0) {
        throw std::invalid_argument("a WAV file needs channels and a sample rate");
    }
    const std::vector<std::uint8_t> data = sample_data(pcm, sample);
    // RIFF, fmt (up to 48 bytes), fact (12), smpl (68), data header: under 200 bytes.
    if (data.size() > std::numeric_limits<std::uint32_t>::max() - 200) {
        throw std::runtime_error("the sound is too long for a WAV file");
    }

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
    file.reserve(12 + chunks.size() + data.size() + 1);
    ByteWriter head(file);
    head.tag("RIFF");
    const std::size_t pad = data.size() % 2;
    head.u32(static_cast<std::uint32_t>(4 + chunks.size() + data.size() + pad));
    head.tag("WAVE");
    head.raw(chunks);
    head.raw(data);
    if (pad != 0) {
        head.u8(0);
    }
    return file;
}

}  // namespace wq::audio
