#include "audio/convolution_ir.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <complex>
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
    if (media.size() < kHeaderSize || read_u16(media, 2) != 2) {
        return std::nullopt;
    }
    const std::size_t block_size = read_u16(media, 0);
    const std::size_t fft_size = read_u32(media, 4);
    const auto sample_rate = read_u32(media, 8);
    const auto channel_config = read_u32(media, 12);
    const unsigned channels = channel_config & 0xFF;
    const std::size_t blocks = read_u32(media, 28);
    // The mono and stereo layouts match WAV channel order. Type 2 uses
    // pairs of truncated IEEE floats and independent, zero-padded blocks.
    if ((channel_config != 0x4101 && channel_config != 0x3102) || !std::has_single_bit(block_size) || block_size < 4 ||
        fft_size != 2 * block_size || sample_rate == 0 || sample_rate > 384000 || blocks == 0 ||
        blocks > read_u32(media, 16) || blocks > (media.size() - kHeaderSize) / 2 ||
        blocks > kMaxSamples / (block_size * channels)) {
        return std::nullopt;
    }

    std::vector<std::size_t> bins(blocks);
    std::size_t total_bins = 0;
    for (std::size_t i = 0; i < blocks; ++i) {
        const auto count = read_u16(media, kHeaderSize + 2 * i);
        if (count > block_size) {
            return std::nullopt;
        }
        bins[i] = count;
        total_bins += count;
    }
    const std::size_t data_offset = (kHeaderSize + 2 * blocks + 15) & ~std::size_t{15};
    if (total_bins != read_u32(media, 32) || data_offset > media.size() ||
        media.size() - data_offset != 4 * channels * total_bins) {
        return std::nullopt;
    }

    Pcm pcm;
    pcm.channels = static_cast<int>(channels);
    pcm.sample_rate = static_cast<int>(sample_rate);
    pcm.samples.resize(blocks * block_size * channels);
    std::vector<Complex> spectrum(fft_size);
    std::vector<Complex> roots(fft_size / 2);
    for (std::size_t i = 0; i < roots.size(); ++i) {
        roots[i] = std::polar(1.0, 2 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(fft_size));
    }

    std::size_t offset = data_offset;
    const double scale = 1.0 / static_cast<double>(fft_size);
    for (unsigned channel = 0; channel < channels; ++channel) {
        for (std::size_t block = 0; block < blocks; ++block) {
            if (bins[block] == 0) {
                continue;
            }
            std::ranges::fill(spectrum, Complex{});
            for (std::size_t bin = 0; bin < bins[block]; ++bin, offset += 4) {
                const float real = std::bit_cast<float>(read_u16(media, offset) << 16);
                const float imag = std::bit_cast<float>(read_u16(media, offset + 2) << 16);
                if (!std::isfinite(real) || !std::isfinite(imag)) {
                    return std::nullopt;
                }
                spectrum[bin] = {real, bin == 0 ? 0.0 : imag};
                if (bin != 0) {
                    spectrum[fft_size - bin] = std::conj(spectrum[bin]);
                }
            }
            inverse_fft(spectrum, roots);
            for (std::size_t i = 0; i < block_size; ++i) {
                const float sample = static_cast<float>(spectrum[i].real() * scale);
                if (!std::isfinite(sample)) {
                    return std::nullopt;
                }
                pcm.samples[(block * block_size + i) * channels + channel] = sample;
            }
        }
    }
    return pcm;
}

}  // namespace wq::audio
