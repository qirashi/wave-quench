#pragma once

#include "audio/pcm.h"

#include <cstdint>
#include <vector>

// MP3 with LAME, in memory: a constant bitrate or LAME's variable one, with
// the LAME tag in the first frame (length and encoder delay for gapless
// players).

namespace wq::audio {

struct Mp3Settings {
    int bitrate = 0;  // kbps of a constant bitrate, 8–320; 0: variable by `vbr`
    int vbr = 2;      // LAME's -V, 0 (best) to 9
};

// Mono or stereo at any rate: LAME picks the nearest MP3 rate (MPEG-1, 2
// or 2.5) and resamples if needed. Throws std::invalid_argument for other
// channels and std::runtime_error if LAME refuses.
std::vector<std::uint8_t> mp3_file(const Pcm& pcm, const Mp3Settings& settings);

}  // namespace wq::audio
