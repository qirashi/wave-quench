#pragma once

#include "core/rtpc.hpp"
#include "project/guid.hpp"
#include "project/xml.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

// <Curve> elements of a .wwu (attenuation curves, RTPC graphs) and the
// crossfade boxes of blend tracks.

namespace wwtools::project {

// The "Flags" property of a curve: 1, +2 for a dB curve, +65536 for a
// filter (LPF/HPF) curve, as Wwise 2019.2 writes them.
std::int64_t curve_flags(CurveScaling scaling, bool filter) noexcept;

// <Curve Name ID> with its Flags and points. First point flags 5, last 37,
// others 0; the shape of each segment on its first point.
XmlElement curve_xml(const Curve& curve, std::string_view name, std::int64_t flags, const Guid& id);

// One place of a child on a blend track: full volume from `left` to `right`,
// with an optional fade in before and fade out after. A fade is set by the
// position where it ends inside the box (fade in) or starts (fade out).
struct CrossfadeBox {
    double left = 0;
    double right = 0;
    std::optional<double> fade_in_end;
    std::optional<double> fade_out_start;
    CurveShape fade_in_shape = CurveShape::Linear;
    CurveShape fade_out_shape = CurveShape::Linear;
};

// The boxes a crossfade curve of a bank was built from (points 0 -> 1 -> 0).
std::vector<CrossfadeBox> crossfade_boxes(const Curve& crossfade);

// <CrossfadingInfo> of a BlendTrackAssoc.
XmlElement crossfading_xml(const CrossfadeBox& box);

}  // namespace wwtools::project
