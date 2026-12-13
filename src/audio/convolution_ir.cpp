#include "audio/convolution_ir.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>

namespace wq::audio {
namespace {

constexpr std::size_t kHeaderSize = 48;
constexpr std::size_t kMaxSamples = 16 * 1024 * 1024;

std::uint32_t read_u16(std::span<const std::uint8_t> bytes, std::size_t offset) {
    return bytes[offset] | (std::uint32_t{bytes[offset + 1]} << 8);
}

std::uint32_t read_u32(std::span<const std::uint8_t> bytes, std::size_t offset) {
    return read_u16(bytes, offset) | (read_u16(bytes, offset + 2) << 16);
}

using Complex = std::complex<double>;

float spectrum_component(std::span<const std::uint8_t> media, std::size_t offset, std::uint16_t media_type) {
    if (media_type == 0 || media_type == 3) {
        return std::bit_cast<float>(read_u32(media, offset));
    }
    const auto bits = read_u16(media, offset);
    if (media_type == 2) {
        return std::bit_cast<float>(bits << 16);
    }
    const auto exponent = (bits >> 10) & 31u;
    const auto fraction = bits & 1023u;
    const float magnitude = exponent == 31 ? std::bit_cast<float>(0x7F800000u)
                                           : std::ldexp(static_cast<float>(fraction + (exponent ? 1024u : 0u)),
                                                        exponent ? static_cast<int>(exponent) - 25 : -24);
    return bits & 0x8000u ? -magnitude : magnitude;
}

void inverse_fft(std::span<Complex> data, std::span<const Complex> roots) {
    for (std::size_t i = 1, reversed = 0; i < data.size(); ++i) {
        std::size_t bit = data.size() / 2;
        for (; (reversed & bit) != 0; bit /= 2) {
            reversed ^= bit;
        }
        reversed ^= bit;
        if (i < reversed) {
            std::swap(data[i], data[reversed]);
        }
    }
    for (std::size_t width = 2; width <= data.size(); width *= 2) {
        const std::size_t half = width / 2;
        const std::size_t step = data.size() / width;
        for (std::size_t start = 0; start < data.size(); start += width) {
            for (std::size_t j = 0; j < half; ++j) {
                const Complex even = data[start + j];
                const Complex odd = data[start + j + half] * roots[j * step];
                data[start + j] = even + odd;
                data[start + j + half] = even - odd;
            }
        }
    }
}

}  // namespace

std::optional<Pcm> decode_convolution_ir(std::span<const std::uint8_t> media) {
    if (media.size() < kHeaderSize) {
        return std::nullopt;
    }
    const auto media_type = static_cast<std::uint16_t>(read_u16(media, 2));
    if (media_type > 3) {
        return std::nullopt;
    }
    const bool overlapping = media_type == 0 || media_type == 3;
    const bool hardware_half = media_type == 1;
    const std::size_t component_size = overlapping ? 4 : 2;
    const std::size_t table_offset = hardware_half ? 128 : kHeaderSize;
    const std::size_t table_stride = hardware_half ? 4 : 2;
    if (media.size() < table_offset) {
        return std::nullopt;
    }
    const std::size_t block_size = read_u16(media, 0);
    const std::size_t fft_size = read_u32(media, 4);
    const std::size_t spectrum_bins = fft_size / 2;
    const auto sample_rate = read_u32(media, 8);
    const auto channel_config = read_u32(media, 12);
    const unsigned channels = channel_config & 0xFF;
    const std::size_t blocks = read_u32(media, 28);
    const std::size_t generated_blocks = read_u32(media, 16);
    const auto speaker_mask = channel_config >> 12;
    const auto config_type = channel_config & 0xF00;
    const bool standard = config_type == 0x100 && (speaker_mask & ~0x3FFFFu) == 0 &&
        static_cast<unsigned>(std::popcount(speaker_mask)) == channels;
    const bool anonymous = config_type == 0 && speaker_mask == 0;
    const bool ambisonic = config_type == 0x200 && speaker_mask == 0 && full_ambisonic_order(channels);
    if ((!standard && !anonymous && !ambisonic) || channels == 0 || block_size < 4 ||
        fft_size != std::bit_ceil(2 * block_size - 1) || sample_rate == 0 || sample_rate > 384000 || blocks == 0 ||
        blocks > generated_blocks || blocks > (media.size() - table_offset) / table_stride ||
        blocks > kMaxSamples / (block_size * channels)) {
        return std::nullopt;
    }

    std::vector<std::size_t> bins(blocks);
    std::size_t total_bins = 0;
    const auto max_bins = read_u16(media, 36);
    const auto granularity = hardware_half ? 32u : media_type == 2 ? 16u : 2u;
    for (std::size_t i = 0; i < blocks; ++i) {
        auto count = read_u16(media, table_offset + table_stride * i);
        if (hardware_half) {
            if (count % 4 != 0 || count != read_u16(media, table_offset + table_stride * i + 2)) {
                return std::nullopt;
            }
            count /= 4;
        }
        if (count > max_bins || count > spectrum_bins || (count != spectrum_bins && count % granularity != 0)) {
            return std::nullopt;
        }
        bins[i] = count;
        total_bins += count;
    }
    const std::size_t alignment = hardware_half ? 128 : 16;
    const std::size_t data_offset = (table_offset + table_stride * blocks + alignment - 1) & ~(alignment - 1);
    // The authoring writer clamps the header's total to at least two bins,
    // even when the threshold removes the entire spectrum.
    if ((total_bins != read_u32(media, 32) && !(total_bins < 2 && read_u32(media, 32) == 2)) || data_offset > media.size() ||
        media.size() - data_offset != 2 * component_size * channels * total_bins) {
        return std::nullopt;
    }

    Pcm pcm;
    pcm.channels = static_cast<int>(channels);
    pcm.sample_rate = static_cast<int>(sample_rate);
    if (!ambisonic) {
        pcm.channel_mask = speaker_mask;
    }
    pcm.ambisonic = ambisonic;
    pcm.convolution = ConvolutionFormat{static_cast<std::uint16_t>(block_size), media_type};
    // At full length Type 0 stores a final [last block, zeros] partition.
    const bool terminal_partition = media_type == 0 && blocks == generated_blocks && blocks > 1;
    pcm.samples.resize((blocks - terminal_partition) * block_size * channels);
    std::vector<Complex> spectrum(fft_size);
    std::vector<Complex> roots(fft_size / 2);
    for (std::size_t i = 0; i < roots.size(); ++i) {
        roots[i] = std::polar(1.0, 2 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(fft_size));
    }

    std::size_t offset = data_offset;
    const double scale = 1.0 / static_cast<double>(fft_size);
    for (unsigned channel = 0; channel < channels; ++channel) {
        // Wwise stores LFE last; WAV orders speakers by mask bit.
        const unsigned lfe = static_cast<unsigned>(std::popcount(speaker_mask & 7u));
        const unsigned wav_channel = (speaker_mask & 8u) == 0 ? channel :
            channel == channels - 1 ? lfe : channel >= lfe ? channel + 1 : channel;
        for (std::size_t block = 0; block < blocks; ++block) {
            if (bins[block] == 0) {
                continue;
            }
            std::ranges::fill(spectrum, Complex{});
            for (std::size_t bin = 0; bin < bins[block]; ++bin, offset += 2 * component_size) {
                const float real = spectrum_component(media, offset, media_type);
                const float imag = spectrum_component(media, offset + component_size, media_type);
                if (!std::isfinite(real) || !std::isfinite(imag)) {
                    return std::nullopt;
                }
                spectrum[bin] = {real, bin == 0 ? 0.0 : imag};
                if (bin != 0) {
                    spectrum[fft_size - bin] = std::conj(spectrum[bin]);
                }
            }
            if (terminal_partition && block == blocks - 1) {
                continue;
            }
            inverse_fft(spectrum, roots);
            // The full-precision engine uses overlap-save: its generator FFTs
            // [previous block, current block] and the runtime emits the second half.
            // The half-precision engine uses independent blocks and overlap-add.
            const std::size_t first_sample = overlapping ? block_size : 0;
            for (std::size_t i = 0; i < block_size; ++i) {
                const double sample = spectrum[first_sample + i].real() * scale;
                if (std::abs(sample) > std::numeric_limits<float>::max()) {
                    return std::nullopt;
                }
                pcm.samples[(block * block_size + i) * channels + wav_channel] = static_cast<float>(sample);
            }
        }
    }
    return pcm;
}

}  // namespace wq::audio
