#include "core/rtpc.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <string_view>
#include <utility>

namespace wwtools {
namespace {

std::vector<CurvePoint> read_points(const NodeView& list, CurveScaling scaling) {
    std::vector<CurvePoint> points;
    for (const NodeView& point : list.items()) {
        points.push_back({point.number_or("From", 0), curve_y(point.number_or("To", 0), scaling),
                          static_cast<CurveShape>(point.integer_or("Interp", 4))});
    }
    return points;
}

// The names the parser gives the curves of the conversion table.
constexpr std::array<std::pair<ObsOccInput, std::string_view>, 2> kObsOccInputs{{
    {ObsOccInput::Obstruction, "CurveObs"},
    {ObsOccInput::Occlusion, "CurveOcc"},
}};
constexpr std::array<std::pair<ObsOccOutput, std::string_view>, 3> kObsOccOutputs{{
    {ObsOccOutput::Volume, "CurveVol"},
    {ObsOccOutput::Lowpass, "CurveLPF"},
    {ObsOccOutput::Highpass, "CurveHPF"},
}};

}  // namespace

double curve_y(double stored, CurveScaling scaling) {
    if (scaling == CurveScaling::Log) {
        return std::pow(10.0, stored);  // frequencies of plugins: log10 of the value
    }
    if (scaling != CurveScaling::DB) {
        return stored;
    }
    // Wwise stores dB symmetrically: 10^(dB/20) - 1 below 0 dB,
    // 1 - 10^(-dB/20) above (checked by building curves with Wwise 2019.2).
    constexpr double kSilence = -200;
    if (stored > 0) {
        return stored >= 1 ? -kSilence : -20.0 * std::log10(1.0 - stored);
    }
    const double gain = 1.0 + stored;
    if (gain <= 1e-10) {
        return kSilence;  // Wwise warns that the point is clamped, but keeps -1 in the bank
    }
    return std::max(kSilence, 20.0 * std::log10(gain));
}

double curve_value(const Curve& curve, double x) {
    const auto& points = curve.points;
    if (points.empty()) {
        return 0;
    }
    if (x <= points.front().x) {
        return points.front().y;
    }
    for (std::size_t i = 1; i < points.size(); ++i) {
        const CurvePoint& from = points[i - 1];
        const CurvePoint& to = points[i];
        if (x > to.x) {
            continue;
        }
        if (from.shape == CurveShape::Constant || to.x <= from.x) {
            return from.y;
        }
        return from.y + (to.y - from.y) * (x - from.x) / (to.x - from.x);
    }
    return points.back().y;
}

Curve read_curve(const NodeView& table) {
    Curve curve;
    curve.scaling = static_cast<CurveScaling>(table.integer_or("eScaling", 0));
    curve.points = read_points(table.list("pRTPCMgr"), curve.scaling);
    return curve;
}

std::string parameter_name(const NodeView& node, std::int64_t param_id) {
    return lut_name(nullptr, param_id, node.node()->root().defs().rtpc_parameter_id());
}

std::vector<Rtpc> read_rtpcs(const NodeView& initial_rtpc) {
    std::vector<Rtpc> rtpcs;
    if (!initial_rtpc) {
        return rtpcs;
    }
    for (const NodeView& item : initial_rtpc.list("pRTPCMgr").items()) {
        Rtpc rtpc;
        rtpc.control_id = item.integer_or("RTPCID", 0);
        rtpc.source = static_cast<RtpcSource>(item.integer_or("rtpcType", 0));
        rtpc.param_id = item.integer_or("ParamID", 0);
        // Modulators have their own parameter table, set on the field by the parser.
        rtpc.param = lut_name(item.field("ParamID"), rtpc.param_id, item.node()->root().defs().rtpc_parameter_id());
        rtpc.accumulation = item.integer_or("rtpcAccum", 0);
        rtpc.curve_id = item.integer_or("rtpcCurveID", 0);
        rtpc.curve = read_curve(item);
        rtpc.index = rtpcs.size();
        rtpcs.push_back(std::move(rtpc));
    }
    return rtpcs;
}

std::vector<SwitchOnParameter> read_switch_parameters(const NodeView& global_settings) {
    std::vector<SwitchOnParameter> groups;
    for (const NodeView& item : global_settings.list("pItems").items()) {
        SwitchOnParameter group;
        group.group_id = item.integer_or("SwitchGroupID", 0);
        group.control_id = item.integer_or("rtpcID", 0);
        group.source = static_cast<RtpcSource>(item.integer_or("rtpcType", 0));
        for (const NodeView& point : item.list("pSwitchMgr").items()) {
            // The switch ID is stored in the float field of a graph point.
            const auto to = static_cast<float>(point.number_or("To", 0));
            group.points.push_back({point.number_or("From", 0), std::bit_cast<std::uint32_t>(to),
                                    static_cast<CurveShape>(point.integer_or("Interp", 9))});
        }
        groups.push_back(std::move(group));
    }
    return groups;
}

std::vector<ObsOccCurve> read_obs_occ_curves(const NodeView& env_settings) {
    std::vector<ObsOccCurve> curves;
    const NodeView table = env_settings.object("ConversionTable");
    for (const auto& [input, input_name] : kObsOccInputs) {
        for (const auto& [output, output_name] : kObsOccOutputs) {
            const NodeView node = table.object(std::format("ObsOccCurve[{}][{}]", input_name, output_name));
            if (!node) {
                continue;  // old banks have no high-pass curves
            }
            ObsOccCurve curve{input, output, node.integer_or("bCurveEnabled", 0) != 0, {}};
            curve.curve.scaling = static_cast<CurveScaling>(node.integer_or("eCurveScaling", 0));
            curve.curve.points = read_points(node.list("aPoints"), curve.curve.scaling);
            curves.push_back(std::move(curve));
        }
    }
    return curves;
}

}  // namespace wwtools
