#pragma once

#include "audio/pcm.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

// Making a .wem that can take the place of another: the same codec, sample
// rate, channels and Vorbis setup, so the game decodes it as the original.
// Wwise Vorbis is encoded with aoTuV, whose codebooks are Wwise's; the
// quality is the one whose setup is the original's (0.7 in the game's files).

namespace wwtools::audio {

// Throws std::runtime_error if the original isn't Wwise Vorbis or no
// quality gives its setup.
std::vector<std::uint8_t> encode_like(std::span<const std::uint8_t> original_wem, const Pcm& pcm);

// Any sound file the decoder reads (WAV, Ogg, FLAC, MP3...), converted to the
// original's channels and rate and encoded like it. `name` gives the format
// by its extension.
std::vector<std::uint8_t> convert_like(std::span<const std::uint8_t> original_wem, std::vector<std::uint8_t> sound,
                                       const std::string& name);

}  // namespace wwtools::audio
