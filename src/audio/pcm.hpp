#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// A whole sound as float samples, to convert it before encoding.

namespace wwtools::audio {

struct Pcm {
    int channels = 0;
    int sample_rate = 0;
    std::vector<float> samples;  // interleaved

    std::size_t frames() const noexcept {
        return channels > 0 ? samples.size() / static_cast<std::size_t>(channels) : 0;
    }
};

// The sound with `channels`: mono is the average of all channels, stereo
// from mono repeats it, more channels to stereo put even ones left and odd
// ones right; other counts keep the first channels and add silent ones.
Pcm with_channels(const Pcm& pcm, int channels);

// The sound at `sample_rate`, with a windowed-sinc filter that keeps what
// both rates can carry.
Pcm resampled(const Pcm& pcm, int sample_rate);

// Both of the above, fewer channels first (less to resample).
Pcm with_format(const Pcm& pcm, int channels, int sample_rate);

// Signed integers of `bits` (8 to 24), clamped. The scale is vgmstream's
// (it divides 16-bit samples by 32767), so 16-bit sound comes back exactly.
std::vector<std::int32_t> integer_samples(const Pcm& pcm, int bits);

}  // namespace wwtools::audio
