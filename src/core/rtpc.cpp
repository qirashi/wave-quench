#include "core/rtpc.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace wwtools {

double curve_y(double stored, CurveScaling scaling) {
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

std::vector<Rtpc> read_rtpcs(const NodeView& initial_rtpc) {
    std::vector<Rtpc> rtpcs;
    if (!initial_rtpc) {
        return rtpcs;
    }
    const auto& defs = initial_rtpc.node()->root().defs();
    for (const NodeView& item : initial_rtpc.list("pRTPCMgr").items()) {
        Rtpc rtpc;
        rtpc.control_id = item.integer_or("RTPCID", 0);
        rtpc.source = static_cast<RtpcSource>(item.integer_or("rtpcType", 0));
        rtpc.param_id = item.integer_or("ParamID", 0);
        const auto name = defs.rtpc_parameter_id().find(rtpc.param_id);
        rtpc.param = name ? std::string(*name) : std::format("0x{:X}", rtpc.param_id);
        rtpc.accumulation = item.integer_or("rtpcAccum", 0);
        rtpc.curve_id = item.integer_or("rtpcCurveID", 0);
        rtpc.curve = read_curve(item);
        rtpcs.push_back(std::move(rtpc));
    }
    return rtpcs;
}

}  // namespace wwtools
