#include "audio/spectrum.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <numbers>

namespace wq::audio {
namespace {

void fft_in_place(std::array<std::complex<float>, kSpectrumFftSize>& data) {
    constexpr std::size_t n = kSpectrumFftSize;

    // Bit-reversal permutation.
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(data[i], data[j]);
        }
    }

    // Iterative Cooley-Tukey radix-2 butterfly stages.
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const float angle = -2.0f * std::numbers::pi_v<float> / static_cast<float>(len);
        const std::complex<float> wlen(std::cos(angle), std::sin(angle));
        const std::size_t half = len >> 1;
        for (std::size_t i = 0; i < n; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            for (std::size_t k = 0; k < half; ++k) {
                const std::complex<float> u = data[i + k];
                const std::complex<float> v = data[i + k + half] * w;
                data[i + k] = u + v;
                data[i + k + half] = u - v;
                w *= wlen;
            }
        }
    }
}

float interpolate_bin(const std::array<float, kSpectrumFftSize / 2 + 1>& mags, double bin) {
    constexpr double kMaxBin = static_cast<double>(kSpectrumFftSize / 2);
    const double clamped = std::clamp(bin, 1.0, kMaxBin);
    const auto lo = static_cast<std::size_t>(std::floor(clamped));
    const std::size_t hi = std::min(lo + 1, kSpectrumFftSize / 2);
    const auto frac = static_cast<float>(clamped - static_cast<double>(lo));
    return mags[lo] * (1.0f - frac) + mags[hi] * frac;
}

}  // namespace

std::array<float, kSpectrumBands> compute_spectrum(std::span<const float> mono_samples, int sample_rate) {
    std::array<float, kSpectrumBands> bands{};
    if (mono_samples.empty()) {
        return bands;
    }

    std::array<std::complex<float>, kSpectrumFftSize> fft{};
    const std::size_t count = std::min(mono_samples.size(), kSpectrumFftSize);
    constexpr float kInvDenom = 1.0f / static_cast<float>(kSpectrumFftSize - 1);
    for (std::size_t i = 0; i < count; ++i) {
        const float window =
            0.5f * (1.0f - std::cos(2.0f * std::numbers::pi_v<float> * static_cast<float>(i) * kInvDenom));
        fft[i] = {mono_samples[i] * window, 0.0f};
    }

    fft_in_place(fft);

    constexpr std::size_t kBins = kSpectrumFftSize / 2;
    constexpr float kNorm = static_cast<float>(kSpectrumFftSize) / 4.0f;
    std::array<float, kBins + 1> mags{};
    for (std::size_t k = 1; k <= kBins; ++k) {
        mags[k] = std::abs(fft[k]) / kNorm;
    }

    const int rate = sample_rate > 0 ? sample_rate : 48000;
    constexpr double kFMin = 40.0;
    const double f_max = std::min(static_cast<double>(rate) * 0.5, 20000.0);
    if (f_max <= kFMin) {
        return bands;
    }

    const double log_ratio = std::log(f_max / kFMin);
    const double bins_per_hz = static_cast<double>(kSpectrumFftSize) / static_cast<double>(rate);
    constexpr double kMaxBin = static_cast<double>(kBins);

    for (std::size_t b = 0; b < kSpectrumBands; ++b) {
        const double t0 = static_cast<double>(b) / static_cast<double>(kSpectrumBands);
        const double t1 = static_cast<double>(b + 1) / static_cast<double>(kSpectrumBands);
        const double f_lo = kFMin * std::exp(log_ratio * t0);
        const double f_hi = kFMin * std::exp(log_ratio * t1);
        const double bin_lo = std::clamp(f_lo * bins_per_hz, 1.0, kMaxBin);
        const double bin_hi = std::clamp(f_hi * bins_per_hz, 1.0, kMaxBin);

        float mag = 0.0f;
        if (std::floor(bin_hi) <= std::ceil(bin_lo)) {
            mag = interpolate_bin(mags, 0.5 * (bin_lo + bin_hi));
        } else {
            const auto start = std::clamp<std::size_t>(static_cast<std::size_t>(std::floor(bin_lo)), 1, kBins);
            const auto end = std::clamp<std::size_t>(static_cast<std::size_t>(std::ceil(bin_hi)), start, kBins);
            for (std::size_t k = start; k <= end; ++k) {
                mag = std::max(mag, mags[k]);
            }
        }

        const float db = 20.0f * std::log10(mag + 1e-7f);
        bands[b] = std::clamp((db + 66.0f) / 62.0f, 0.0f, 1.0f);
    }

    return bands;
}

std::vector<float> smooth_envelope(std::span<const float> rms) {
    std::vector<float> out(rms.begin(), rms.end());
    if (rms.size() < 3) {
        return out;
    }
    for (std::size_t i = 1; i + 1 < rms.size(); ++i) {
        out[i] = 0.25f * rms[i - 1] + 0.5f * rms[i] + 0.25f * rms[i + 1];
    }
    return out;
}

}  // namespace wq::audio
