#include "project/curves.hpp"

#include "project/wwise_object.hpp"

#include <string>

namespace wwtools::project {
namespace {

// SegmentShape of a point; Linear is the default and not written.
std::string_view segment_shape(CurveShape shape) noexcept {
    switch (shape) {
        case CurveShape::Log3: return "Log3";
        case CurveShape::Sine: return "Log2";
        case CurveShape::Log1: return "Log1";
        case CurveShape::InvSCurve: return "InvertedSCurve";
        case CurveShape::SCurve: return "SCurve";
        case CurveShape::Exp1: return "Exp1";
        case CurveShape::SineRecip: return "Exp2";
        case CurveShape::Exp3: return "Exp3";
        case CurveShape::Constant: return "Constant";
        case CurveShape::Linear: return {};
    }
    return {};
}

constexpr double kSilenceDb = -200;
constexpr double kNearSilence = -199;

// Wwise writes a flat segment between two equal points as Constant. A
// silent segment that isn't Constant in the bank gets its end at -199 dB:
// still stored as -1 in a float, and the shape is kept (checked with
// Wwise 2019.2 on the bus curves of the game).
bool silent_flat_end(const Curve& curve, std::size_t index) {
    if (index == 0 || curve.scaling != CurveScaling::DB) {
        return false;
    }
    const CurvePoint& previous = curve.points[index - 1];
    return curve.points[index].y == kSilenceDb && previous.y == kSilenceDb && previous.shape != CurveShape::Constant;
}

}  // namespace

std::int64_t curve_flags(CurveScaling scaling, bool filter) noexcept {
    std::int64_t flags = 1;
    if (scaling == CurveScaling::DB) {
        flags |= 2;
    }
    if (filter) {
        flags |= 0x10000;
    }
    return flags;
}

XmlElement curve_xml(const Curve& curve, std::string_view name, std::int64_t flags, const Guid& id) {
    XmlElement element("Curve");
    element.attr("Name", std::string(name)).attr("ID", id.text());
    element.add("PropertyList").add(property_xml({"Flags", PropType::Int32, flags}));
    XmlElement& points = element.add("PointList");
    for (std::size_t i = 0; i < curve.points.size(); ++i) {
        const CurvePoint& source = curve.points[i];
        const bool first = i == 0;
        const bool last = i + 1 == curve.points.size();
        XmlElement& point = points.add("Point");
        point.add("XPos").text(real_text(source.x));
        point.add("YPos").text(real_text(silent_flat_end(curve, i) ? kNearSilence : source.y));
        point.add("Flags").text(first ? "5" : last ? "37" : "0");
        if (const std::string_view shape = segment_shape(source.shape); !shape.empty() && !last) {
            point.add("SegmentShape").text(std::string(shape));
        }
    }
    return element;
}

}  // namespace wwtools::project
