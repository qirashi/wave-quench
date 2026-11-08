#pragma once

#include "core/bank_view.hpp"
#include "core/rtpc.hpp"

#include <cstdint>
#include <vector>

// Ducking of a bus: while it plays, other busses are turned down
// (ToDuckList of CAkBus). Read for the project export, and later for playback.

namespace wwtools {

struct Duck {
    std::int64_t bus_id = 0;  // the bus turned down
    double volume = 0;        // dB
    double fade_out_ms = 0;   // going down
    double fade_in_ms = 0;    // coming back
    CurveShape curve = CurveShape::Linear;
    std::int64_t target = 0;  // AkPropID of the property turned down: 0 Volume, 5 BusVolume
};

// The ducks of a bus's initial values.
std::vector<Duck> read_ducks(const NodeView& bus_initial);

}  // namespace wwtools
