#pragma once

#include "core/bank_view.hpp"

#include <cstdint>
#include <optional>
#include <vector>

// 3D position automation of an object (PositioningParams of a bank): paths of
// points the emitter or listener moves along, and how the paths are played.
// Read for the project export, and later for playback.

namespace wwtools {

struct PathVertex {
    double x = 0;
    double y = 0;  // height
    double z = 0;
    std::int64_t duration_ms = 0;  // time to the next point; 0 for the last
};

struct AutomationPath {
    std::vector<PathVertex> vertices;
    double x_range = 0;  // random offset of the whole path, per axis
    double y_range = 0;
    double z_range = 0;
};

struct PositionAutomation {
    bool random = false;      // else in sequence
    bool continuous = false;  // else one path per play (step)
    bool new_path_each_sound = false;
    bool looping = false;
    std::int64_t transition_ms = 0;
    std::vector<AutomationPath> paths;
};

// The automation of positioning params whose 3D position type is automated;
// nullopt otherwise.
std::optional<PositionAutomation> read_position_automation(const NodeView& positioning);

}  // namespace wwtools
