#include "core/paths.hpp"

#include <cstddef>

namespace wwtools {
namespace {

// Bits of ePathMode (AkPathMode).
constexpr std::int64_t kRandomBit = 1;
constexpr std::int64_t kContinuousBit = 2;
constexpr std::int64_t kPickNewPathBit = 4;

std::vector<PathVertex> read_vertices(const NodeView& positioning) {
    std::vector<PathVertex> vertices;
    for (const NodeView& item : positioning.list("pVertices").items()) {
        vertices.push_back({item.number_or("Vertex.X", 0), item.number_or("Vertex.Y", 0),
                            item.number_or("Vertex.Z", 0), item.integer_or("Duration", 0)});
    }
    return vertices;
}

}  // namespace

std::optional<PositionAutomation> read_position_automation(const NodeView& positioning) {
    const NodeView bits(positioning.field("uBitsPositioning"));
    if (bits.integer_or("e3DPositionType", 0) == 0 || !positioning.field("ePathMode")) {
        return std::nullopt;
    }
    const std::int64_t mode = positioning.integer_or("ePathMode", 0);
    PositionAutomation automation;
    automation.random = (mode & kRandomBit) != 0;
    automation.continuous = (mode & kContinuousBit) != 0;
    automation.new_path_each_sound = (mode & kPickNewPathBit) != 0;
    automation.looping = NodeView(positioning.field("uBits3d")).integer_or("bIsLooping", 0) != 0;
    automation.transition_ms = positioning.integer_or("TransitionTime", 0);

    const std::vector<PathVertex> vertices = read_vertices(positioning);
    const std::vector<NodeView> ranges = positioning.list("Params").items();
    const std::vector<NodeView> items = positioning.list("pPlayListItems").items();
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto offset = static_cast<std::size_t>(items[i].integer_or("ulVerticesOffset", 0));
        const auto count = static_cast<std::size_t>(items[i].integer_or("iNumVertices", 0));
        AutomationPath path;
        for (std::size_t v = offset; v < offset + count && v < vertices.size(); ++v) {
            path.vertices.push_back(vertices[v]);
        }
        if (i < ranges.size()) {
            path.x_range = ranges[i].number_or("fXRange", 0);
            path.y_range = ranges[i].number_or("fYRange", 0);
            path.z_range = ranges[i].number_or("fZRange", 0);
        }
        automation.paths.push_back(std::move(path));
    }
    return automation;
}

}  // namespace wwtools
