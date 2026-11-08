#include "project/curves.hpp"

#include "project/wwise_object.hpp"

#include <cmath>
#include <string>

namespace wwtools::project {
namespace {

// SegmentShape as a .wwu names it.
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
        case CurveShape::Linear: return "Linear";
    }
    return {};
}

constexpr double kSilenceDb = -200;
constexpr double kNearSilence = -199;

// The float a bank stores for a Y in property units (inverse of curve_y).
double stored_y(double y, CurveScaling scaling) {
    switch (scaling) {
        case CurveScaling::DB: return y >= 0 ? 1.0 - std::pow(10.0, -y / 20.0) : std::pow(10.0, y / 20.0) - 1.0;
        case CurveScaling::Log: return std::log10(y);
        default: return y;
    }
}

// A Y next to `y` that the bank stores as the same float.
double nudged_y(double y, CurveScaling scaling) {
    const auto stored = static_cast<float>(stored_y(y, scaling));
    for (double step = 1e-12; step < 1e-3; step *= 2) {
        for (const double candidate : {y + step, y - step}) {
            if (static_cast<float>(stored_y(candidate, scaling)) == stored && real_text(candidate) != real_text(y)) {
                return candidate;
            }
        }
    }
    return y;
}

// Wwise writes a flat segment between two equal points as Constant. When the
// bank keeps another shape there, the end point is written a hair away:
// still the same float in the bank, and the shape is kept. Silence ends at
// -199 dB, also -1 in a float (checked with Wwise 2019.2 on the bus curves
// of the game).
double written_y(const Curve& curve, std::size_t index) {
    const double y = curve.points[index].y;
    if (index == 0) {
        return y;
    }
    const CurvePoint& previous = curve.points[index - 1];
    if (previous.y != y || previous.shape == CurveShape::Constant) {
        return y;
    }
    if (curve.scaling == CurveScaling::DB && y == kSilenceDb) {
        return kNearSilence;
    }
    return nudged_y(y, curve.scaling);
}

}  // namespace

std::int64_t curve_flags(CurveScaling scaling, bool filter) noexcept {
    std::int64_t flags = 1;
    if (scaling == CurveScaling::DB) {
        flags |= 2;
    } else if (scaling == CurveScaling::Log) {
        flags |= 4;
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
        point.add("YPos").text(real_text(written_y(curve, i)));
        point.add("Flags").text(first ? "5" : last ? "37" : "0");
        if (source.shape != CurveShape::Linear && !last) {  // Linear is the default
            point.add("SegmentShape").text(std::string(segment_shape(source.shape)));
        }
    }
    return element;
}

std::vector<CrossfadeBox> crossfade_boxes(const Curve& crossfade) {
    const std::vector<CurvePoint>& points = crossfade.points;
    const auto full = [&](std::size_t i) { return points[i].y >= 0.5; };
    std::vector<CrossfadeBox> boxes;
    std::size_t i = 0;
    while (i < points.size()) {
        CrossfadeBox box;
        box.left = points[i].x;
        if (!full(i)) {  // fade in from the edge of the box
            box.fade_in_shape = points[i].shape;
            if (++i == points.size()) {
                break;  // a curve that never reaches full volume
            }
            box.fade_in_end = points[i].x;
        }
        std::size_t last_full = i;
        while (last_full + 1 < points.size() && full(last_full + 1)) {
            ++last_full;
        }
        box.fade_out_shape = points[last_full].shape;
        if (last_full + 1 < points.size()) {  // fade out to the edge of the box
            box.fade_out_start = points[last_full].x;
            box.right = points[last_full + 1].x;
            i = last_full + 2;
        } else {
            box.right = points[last_full].x;
            i = last_full + 1;
        }
        boxes.push_back(box);
    }
    return boxes;
}

XmlElement crossfading_xml(const CrossfadeBox& box) {
    XmlElement info("CrossfadingInfo");
    const auto edge = [&](std::string_view side, double edge_pos, const std::optional<double>& fade, CurveShape shape) {
        const std::string prefix(side);
        info.add(prefix + "EdgePos").text(real_text(edge_pos));
        info.add(prefix + "FadingMode").text(fade ? "Manual" : "None");
        info.add(prefix + "FadingSegmentShape").text(std::string(segment_shape(shape)));
        if (fade) {
            info.add(prefix + "FadingPos").text(real_text(*fade));
        }
    };
    edge("Left", box.left, box.fade_in_end, box.fade_in_shape);
    edge("Right", box.right, box.fade_out_start, box.fade_out_shape);
    return info;
}

}  // namespace wwtools::project
