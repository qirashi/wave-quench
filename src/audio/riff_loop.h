#pragma once

#include "audio/pcm.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// The loop of a RIFF sound (WAV, .wem): the first loop of its "smpl" chunk,
// whose end is the last frame of the loop.

namespace wq::audio {

// None if the data isn't a little-endian RIFF WAVE or has no loop.
std::optional<PcmLoop> read_riff_loop(std::span<const std::uint8_t> riff);

// The "smpl" chunk with its tag and size: one forward loop, the rest zeros
// but the sample period. Throws std::invalid_argument for an empty loop.
std::vector<std::uint8_t> smpl_chunk(const PcmLoop& loop, std::uint32_t sample_period);

// The sample period of a WAV: nanoseconds per frame. Wwise puts the sample
// rate there in a .wem.
std::uint32_t wav_sample_period(int sample_rate);

}  // namespace wq::audio
