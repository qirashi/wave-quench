#pragma once

#include "core/bank_view.hpp"
#include "core/rtpc.hpp"

#include <cstdint>
#include <vector>

// Tracks of a blend container (CAkLayer). A track plays some children of the
// container; the volume of each child follows the track's game parameter by a
// crossfade curve. Read once from the parsed bank for the project export, and
// later for playback with game parameter values.

namespace wwtools {

struct BlendChild {
    std::int64_t child_id = 0;
    // Volume of the child by the game parameter, from 0 (silent) to 1 (full);
    // the shapes of the points are the fades. No points: always full.
    Curve crossfade;
};

struct BlendTrack {
    std::int64_t id = 0;
    std::int64_t control_id = 0;  // 0: no crossfade
    RtpcSource source = RtpcSource::GameParameter;
    std::vector<Rtpc> rtpcs;  // properties of the whole track by game parameters
    std::vector<BlendChild> children;
};

// "pLayers" of the initial values of a CAkLayerCntr.
std::vector<BlendTrack> read_blend_tracks(const NodeView& layer_container);

}  // namespace wwtools
