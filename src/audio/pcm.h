#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// A whole sound as float samples, to convert it before encoding.

namespace wq::audio {

// The part of a sound that repeats while it loops, in frames.
struct PcmLoop {
    std::int64_t start = 0;
    std::int64_t end = 0;  // the first frame after the loop
};

// A cue point the game can get a callback at (a "cue " of a WAV or .wem).
struct PcmMarker {
    std::int64_t frame = 0;
    std::uint32_t id = 0;
    std::string label;  // its "labl" in LIST adtl, as stored
};

struct ConvolutionFormat {
    std::uint16_t block_size;
    std::uint16_t media_type;
};

constexpr bool full_ambisonic_order(int channels) noexcept {
    return channels == 1 || channels == 4 || channels == 9 || channels == 16;
}

struct Pcm {
    int channels = 0;
    int sample_rate = 0;
    std::vector<float> samples;  // interleaved
    std::optional<PcmLoop> loop{};  // the source's own (the "smpl" of a WAV)
    std::vector<PcmMarker> markers{};
    std::optional<std::uint32_t> channel_mask{};  // explicit WAV speaker mask, if known
    bool ambisonic = false;                     // ACN/SN3D in memory
    std::optional<ConvolutionFormat> convolution{};

    std::size_t frames() const noexcept {
        return channels > 0 ? samples.size() / static_cast<std::size_t>(channels) : 0;
    }
};

// The loop within the sound: cut to its frames; none if nothing is left.
std::optional<PcmLoop> loop_within(std::optional<PcmLoop> loop, std::size_t frames);

// The markers from the start to the end of the sound (one at the end too).
std::vector<PcmMarker> markers_within(std::vector<PcmMarker> markers, std::size_t frames);

// The sound with `channels`: mono is the average of all channels, stereo
// from mono repeats it, more channels to stereo put even ones left and odd
// ones right; other counts keep the first channels and add silent ones.
// Ambisonics keeps the matching ACN coefficients and requires a complete target order.
Pcm with_channels(const Pcm& pcm, int channels);

// The sound at `sample_rate`, with a windowed-sinc filter that keeps what
// both rates can carry. The loop and the markers move to the same times.
Pcm resampled(const Pcm& pcm, int sample_rate);

// Both of the above, fewer channels first (less to resample).
Pcm with_format(const Pcm& pcm, int channels, int sample_rate);

// Signed integers of `bits` (8 to 24), clamped. The scale is vgmstream's
// (it divides 16-bit samples by 32767), so 16-bit sound comes back exactly.
std::vector<std::int32_t> integer_samples(const Pcm& pcm, int bits);

}  // namespace wq::audio
