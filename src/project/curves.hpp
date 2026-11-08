#pragma once

#include "core/rtpc.hpp"
#include "project/guid.hpp"
#include "project/xml.hpp"

#include <cstdint>
#include <string_view>

// <Curve> elements of a .wwu: attenuation curves and RTPC graphs.

namespace wwtools::project {

// The "Flags" property of a curve: 1, +2 for a dB curve, +65536 for a
// filter (LPF/HPF) curve, as Wwise 2019.2 writes them.
std::int64_t curve_flags(CurveScaling scaling, bool filter) noexcept;

// <Curve Name ID> with its Flags and points. First point flags 5, last 37,
// others 0; the shape of each segment on its first point.
XmlElement curve_xml(const Curve& curve, std::string_view name, std::int64_t flags, const Guid& id);

}  // namespace wwtools::project
