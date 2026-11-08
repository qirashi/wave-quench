#include "core/rtpc.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

namespace wwtools {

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

Curve read_curve(const NodeView& table) {
    Curve curve;
    curve.scaling = static_cast<CurveScaling>(table.integer_or("eScaling", 0));
    for (const NodeView& point : table.list("pRTPCMgr").items()) {
        curve.points.push_back({point.number_or("From", 0), curve_y(point.number_or("To", 0), curve.scaling),
                                static_cast<CurveShape>(point.integer_or("Interp", 4))});
    }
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

}  // namespace wwtools
