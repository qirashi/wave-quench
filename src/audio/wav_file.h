#pragma once

#include "audio/pcm.h"

#include <cstdint>
#include <vector>

// A sound as a WAV file. More than two channels get WAVE_FORMAT_EXTENSIBLE
// with the usual speaker mask for their count.

namespace wq::audio {

enum class WavSample : std::uint8_t { Pcm16, Pcm24, Float32 };

// Throws std::runtime_error if the sound doesn't fit in 4 GB.
std::vector<std::uint8_t> wav_file(const Pcm& pcm, WavSample sample);

}  // namespace wq::audio
