#pragma once

#include "audio/pcm.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// The chunks of a new .wem before its "data", in Wwise's order: "fmt ",
// the loop in "smpl" (Wwise puts the sample rate as its period), optional
// analysis data in "akd ", then the markers in "cue " and LIST "adtl".
// Markers past `frames` are left out.

namespace wq::audio {

struct WemChunks {
    std::span<const std::uint8_t> fmt;  // the payload
    std::optional<PcmLoop> loop;
    std::span<const PcmMarker> markers;
    int sample_rate = 0;
    std::size_t frames = 0;
    std::span<const std::uint8_t> akd;  // optional "akd " payload
};

std::vector<std::uint8_t> wem_chunks(const WemChunks& chunks);

}  // namespace wq::audio
