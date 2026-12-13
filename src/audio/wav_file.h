#pragma once

#include "audio/pcm.h"

#include <cstdint>
#include <span>
#include <vector>

// WAV channel metadata, including FuMa B-format for Ambisonics.

namespace wq::audio {

enum class WavSample : std::uint8_t { Pcm16, Pcm24, Float32 };

struct WavChannels {
    std::optional<std::uint32_t> mask;
    bool fuma = false;
};

// Expose the B-format samples to the PCM decoder while preserving their layout separately.
WavChannels prepare_wav_decode(std::span<std::uint8_t> file);
void unpack_fuma(Pcm& pcm);

// Throws std::runtime_error if the sound doesn't fit in 4 GB.
std::vector<std::uint8_t> wav_file(const Pcm& pcm, WavSample sample);

}  // namespace wq::audio
