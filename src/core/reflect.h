#pragma once

#include "core/rtpc.h"

#include <span>

namespace wq {

inline constexpr std::int64_t kReflect = 0x00AB0003;
inline constexpr std::size_t kReflectMaxPoints = 4096;

struct ReflectPoint {
    float x = 0;
    float stored_y = 0;
    std::uint32_t shape = 4;

    friend bool operator==(const ReflectPoint&, const ReflectPoint&) = default;
};

struct ReflectCurveSpec {
    std::uint16_t name_index;
    std::string_view project_name;
    i18n::Text label;
    CurveScaling scaling;
};

struct ReflectCurve {
    std::uint16_t id;
    const ReflectCurveSpec* spec;
    std::vector<ReflectPoint> points;
    std::size_t offset;  // start of this curve's header in the parameter block

    Curve authored() const;
};

std::optional<std::vector<ReflectCurve>> reflect_curves(std::span<const std::uint8_t> block);

// Replaces one curve table entry in a little-endian Reflect (<= v141) parameter block.
std::vector<std::uint8_t> replace_reflect_curve(std::span<const std::uint8_t> block, std::uint16_t id,
                                                std::span<const ReflectPoint> points);

}  // namespace wq
