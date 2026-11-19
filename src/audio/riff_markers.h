#pragma once

#include "audio/pcm.h"

#include <cstdint>
#include <span>
#include <vector>

// Markers of a RIFF sound: the points of "cue " and their names in the
// "labl" entries of LIST "adtl".
//
// WAV editors keep the frame in dwSampleOffset; Wwise writes it to
// dwPosition and leaves dwSampleOffset 0, with fccChunk "data" and zero chunk
// and block starts. A .wem gets them as Wwise writes them.

namespace wq::audio {

// None if the data isn't a RIFF WAVE or has no "cue ".
std::vector<PcmMarker> read_riff_markers(std::span<const std::uint8_t> riff);

// Where a "cue " point keeps its frame.
enum class CueStyle : std::uint8_t {
    Wav,  // dwPosition and dwSampleOffset, for sound editors
    Wem,  // dwPosition only, as Wwise writes it
};

// "cue " and, if a marker has a name, LIST "adtl", with their headers; nothing
// without markers. Throws std::invalid_argument for a frame "cue " can't hold.
std::vector<std::uint8_t> marker_chunks(std::span<const PcmMarker> markers, CueStyle style);

}  // namespace wq::audio
