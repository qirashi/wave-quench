#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace wq::audio {

inline constexpr std::size_t kSpectrumFftSize = 1024;
inline constexpr std::size_t kSpectrumBands = 64;

// Computes normalized (0..1) logarithmic frequency spectrum bands from mono
// PCM samples using a Hann-windowed radix-2 FFT.
std::array<float, kSpectrumBands> compute_spectrum(std::span<const float> mono_samples, int sample_rate);

// Applies a single 3-tap smoothing pass over an RMS envelope curve.
std::vector<float> smooth_envelope(std::span<const float> rms);

}  // namespace wq::audio
