#pragma once

#include "audio/pcm.hpp"

#include <cstdint>
#include <vector>

// A sound as a FLAC file (RFC 9639), in the streamable subset: blocks of 4096
// frames, fixed and LPC predictors up to order 12, stereo decorrelation,
// partitioned Rice residuals, the MD5 of the audio in STREAMINFO.

namespace wwtools::audio {

// `bits` is 16 or 24; 1 to 8 channels. Throws std::invalid_argument otherwise.
std::vector<std::uint8_t> flac_file(const Pcm& pcm, int bits);

}  // namespace wwtools::audio
