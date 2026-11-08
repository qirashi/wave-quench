#pragma once

#include "audio/pcm.hpp"

#include <cstdint>
#include <vector>

// A sound as an Ogg Vorbis file, encoded with aoTuV.

namespace wwtools::audio {

// `quality` as oggenc takes it, from -1 to 10. Throws std::invalid_argument
// outside it, std::runtime_error if aoTuV refuses the format.
std::vector<std::uint8_t> ogg_vorbis_file(const Pcm& pcm, float quality);

}  // namespace wwtools::audio
