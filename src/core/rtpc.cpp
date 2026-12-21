#include "core/rtpc.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <numbers>
#include <string_view>
#include <utility>

namespace wq {
namespace {

using i18n::Text;

std::vector<CurvePoint> read_points(const NodeView& list, CurveScaling scaling) {
    std::vector<CurvePoint> points;
    for (const NodeView& point : list.items()) {
        points.push_back({point.number_or("From", 0), curve_y(point.number_or("To", 0), scaling),
                          static_cast<CurveShape>(point.integer_or("Interp", 4)), point.field("From"),
                          point.field("To"), point.field("Interp")});
    }
    return points;
}

constexpr Choice kCurveShapes[] = {
    {0, "Logarithmic (Base 3)", Text::ChoiceCurveLog3},
    {1, "Sine (Constant Power Fade In)", Text::ChoiceCurveSine},
    {2, "Logarithmic (Base 1.41)", Text::ChoiceCurveLog1},
    {3, "Inverted S-Curve", Text::ChoiceCurveInvSCurve},
    {4, "Linear", Text::ChoiceCurveLinear},
    {5, "S-Curve", Text::ChoiceCurveSCurve},
    {6, "Exponential (Base 1.41)", Text::ChoiceCurveExp1},
    {7, "Reciprocal Sine (Constant Power Fade Out)", Text::ChoiceCurveSineRecip},
    {8, "Exponential (Base 3)", Text::ChoiceCurveExp3},
    {9, "Constant", Text::ChoiceCurveConstant},
};

constexpr double kSilence = -200;  // dB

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

const ValueSpec& curve_shape_spec() {
    static constexpr ValueSpec spec{Editor::Choice, std::nullopt, kCurveShapes};
    return spec;
}

double curve_y(double stored, CurveScaling scaling) {
    if (scaling == CurveScaling::Log) {
        return std::pow(10.0, stored);  // frequencies of plugins: log10 of the value
    }
    if (scaling != CurveScaling::DB) {
        return stored;
    }
    // dB are stored symmetrically: 10^(dB/20) - 1 below 0 dB,
    // 1 - 10^(-dB/20) above (checked by building curves with 2019.2).
    if (stored > 0) {
        return stored >= 1 ? -kSilence : -20.0 * std::log10(1.0 - stored);
    }
    const double gain = 1.0 + stored;
    if (gain <= 1e-10) {
        return kSilence;  // the point is reported as clamped, but the bank keeps -1
    }
    return std::max(kSilence, 20.0 * std::log10(gain));
}

std::optional<double> curve_stored(double y, CurveScaling scaling) {
    if (scaling == CurveScaling::Log) {
        return y > 0 ? std::optional(std::log10(y)) : std::nullopt;
    }
    if (scaling != CurveScaling::DB) {
        return y;
    }
    if (y <= kSilence) {
        return -1.0;
    }
    if (y >= -kSilence) {
        return 1.0;
    }
    return y > 0 ? 1.0 - std::pow(10.0, -y / 20.0) : std::pow(10.0, y / 20.0) - 1.0;
}

double curve_ratio(CurveShape shape, double t) {
    constexpr double kPi = std::numbers::pi;
    t = std::clamp(t, 0.0, 1.0);
    switch (shape) {
        case CurveShape::Log3: return 1 - std::pow(1 - t, 3);
        case CurveShape::Sine: return std::sin(t * kPi / 2);
        case CurveShape::Log1: return 0.5 * t * (3 - t);
        case CurveShape::InvSCurve: return t < 0.5 ? std::sin(t * kPi) / 2 : 1 - std::sin(t * kPi) / 2;
        case CurveShape::SCurve: return (1 - std::cos(t * kPi)) / 2;
        case CurveShape::Exp1: return 0.5 * t * (t + 1);
        case CurveShape::SineRecip: return 1 - std::cos(t * kPi / 2);
        case CurveShape::Exp3: return std::pow(t, 3);
        case CurveShape::Constant: return 0;
        case CurveShape::Linear: break;
    }
    return t;
}

namespace {

// Verified against the v135 and v150 sound engines.
double curve_ratio_wwise(CurveShape shape, double t, std::uint32_t bank_version) {
    if (t <= 0 || t >= 1) {
        return curve_ratio(shape, t);
    }
    constexpr double kPi = std::numbers::pi;
    switch (shape) {
        case CurveShape::Sine: {
            const double angle = t * kPi / 2;
            return angle * (0.98676056 + angle * (0.05066058 + angle * (-0.23221101 + angle * 0.036957528)));
        }
        case CurveShape::InvSCurve: {
            const double angle = std::min(t, 1 - t) * kPi;
            const double squared = angle * angle;
            const double half_sine = (((0.0041531627 - 0.00009181827 * squared) * squared -
                                       0.083324142) * squared + 0.4999983) * angle;
            return t > 0.5 ? 1 - half_sine : half_sine;
        }
        case CurveShape::SCurve: {
            const double angle = t * kPi;
            const double squared = angle * angle;
            const double value =
                ((0.00048483399 * squared - 0.01961384) * squared + 0.24767479) * squared + 0.00069670216;
            return bank_version == 135 ? value : std::min(1.0, value);
        }
        case CurveShape::SineRecip: {
            const double angle = t * kPi / 2;
            const double squared = angle * angle;
            return 1 - (((0.04148775 - 0.0012712094 * squared) * squared - 0.49991244) *
                        squared + 0.99999332);
        }
        default: return curve_ratio(shape, t);
    }
}

double interpolate_curve(const Curve& curve, double x, CurveScaling scale) {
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
        if (x >= to.x) {
            continue;
        }
        if (to.x <= from.x) {
            return from.y;
        }
        const double t = (x - from.x) / (to.x - from.x);
        return curve_segment_value(from, to, t, scale, curve.bank_version);
    }
    return points.back().y;
}

}  // namespace

double curve_ratio(CurveShape shape, double t, std::uint32_t bank_version) {
    return bank_version == 135 || bank_version == 150 ? curve_ratio_wwise(shape, t, bank_version)
                                                      : curve_ratio(shape, t);
}

double curve_segment_value(const CurvePoint& from, const CurvePoint& to, double t, CurveScaling scaling,
                           std::uint32_t bank_version) {
    const double ratio = curve_ratio(from.shape, t, bank_version);
    if (scaling == CurveScaling::DB || scaling == CurveScaling::Log) {
        const auto from_stored = curve_stored(from.y, scaling);
        const auto to_stored = curve_stored(to.y, scaling);
        if (from_stored && to_stored) {
            return curve_y(std::lerp(*from_stored, *to_stored, ratio), scaling);
        }
    }
    return std::lerp(from.y, to.y, ratio);
}

double curve_value(const Curve& curve, double x) {
    return interpolate_curve(curve, x, CurveScaling::None);
}

double rtpc_curve_value(const Curve& curve, double x) {
    // The Wwise evaluator interpolates the stored values before applying the scale.
    return interpolate_curve(curve, x, curve.scaling);
}

namespace {

// The shape of the curve between x0 and x1; none where it doesn't change there.
std::optional<CurveShape> changing_shape(const Curve& curve, double x0, double x1) {
    if (curve_value(curve, x0) == curve_value(curve, x1)) {
        return std::nullopt;
    }
    const double middle = (x0 + x1) / 2;
    for (std::size_t i = 1; i < curve.points.size(); ++i) {
        if (curve.points[i - 1].x <= middle && middle <= curve.points[i].x) {
            return curve.points[i - 1].shape;
        }
    }
    return CurveShape::Linear;
}

}  // namespace

Curve sum_curves(const Curve& a, const Curve& b) {
    if (a.points.empty() || b.points.empty()) {
        return a.points.empty() ? b : a;
    }
    std::vector<double> xs;
    for (const Curve* curve : {&a, &b}) {
        for (const CurvePoint& point : curve->points) {
            xs.push_back(point.x);
        }
    }
    std::ranges::sort(xs);
    const auto [last, end] = std::ranges::unique(xs);
    xs.erase(last, end);
    Curve sum;
    sum.scaling = a.scaling;
    for (std::size_t i = 0; i < xs.size(); ++i) {
        CurveShape shape = CurveShape::Linear;
        if (i + 1 < xs.size()) {
            const auto from_a = changing_shape(a, xs[i], xs[i + 1]);
            const auto from_b = changing_shape(b, xs[i], xs[i + 1]);
            if (from_a.has_value() != from_b.has_value()) {
                shape = from_a ? *from_a : *from_b;  // the other one adds a constant: the shape holds
            }
        }
        sum.points.push_back({xs[i], curve_value(a, xs[i]) + curve_value(b, xs[i]), shape});
    }
    return sum;
}

Curve read_curve(const NodeView& table) {
    Curve curve;
    if (table) {
        curve.bank_version = table.node()->root().version();
    }
    curve.scaling = static_cast<CurveScaling>(table.integer_or("eScaling", 0));
    const NodeView list = table.list("pRTPCMgr");
    curve.points = read_points(list, curve.scaling);
    if (list && list.node()->kind() == wwiser::NodeKind::List) {
        curve.count = static_cast<const wwiser::List*>(list.node())->count_field();
    }
    return curve;
}

std::string parameter_name(const NodeView& node, std::int64_t param_id) {
    return lut_name(nullptr, param_id, node.node()->root().defs().rtpc_parameter_id());
}

bool is_plugin_sync_node(const wwiser::Node* node) noexcept {
    for (const wwiser::Node* current = node; current != nullptr; current = current->parent()) {
        if (current->kind() == wwiser::NodeKind::Object) {
            const std::string_view name = current->name();
            if (name == "FxBaseInitialValues" || name == "CAkFxShareSet" || name == "CAkFxCustom") {
                return true;
            }
        }
    }
    return false;
}

std::optional<std::string> bypass_fx_parameter_name(const wwiser::Root& root, std::int64_t param_id) {
    const auto slot = param_id >> 8;
    if (root.version() >= 146 && root.defs().prop_id().find(param_id & 0xFF) == "BypassFX" && slot >= 0 && slot < 255) {
        return std::format("BypassFX{}", slot);
    }
    return std::nullopt;
}

RtpcSource read_rtpc_source(const NodeView& node) {
    if (!node || !node.field("rtpcType")) {
        return RtpcSource::GameParameter;
    }
    const auto name = node.node()->root().defs().rtpc_type().find(node.integer_or("rtpcType", -1));
    if (name == "GameParameter") return RtpcSource::GameParameter;
    if (name == "MIDIParameter") return RtpcSource::MidiParameter;
    if (name == "Modulator") return RtpcSource::Modulator;
    if (name == "Switch") return RtpcSource::Switch;
    if (name == "State") return RtpcSource::State;
    return RtpcSource::Unknown;
}

std::vector<Rtpc> read_rtpcs(const NodeView& initial_rtpc) {
    std::vector<Rtpc> rtpcs;
    if (!initial_rtpc) {
        return rtpcs;
    }
    const bool plugin_sync = is_plugin_sync_node(initial_rtpc.node());
    for (const NodeView& item : initial_rtpc.list("pRTPCMgr").items()) {
        Rtpc rtpc;
        rtpc.control_id = item.integer_or("RTPCID", 0);
        rtpc.source = read_rtpc_source(item);
        rtpc.param_id = item.integer_or("ParamID", 0);
        // Modulators have their own parameter table, set on the field by the parser.
        const auto* param_field = item.field("ParamID");
        const auto& root = item.node()->root();
        const auto& rtpc_table = root.defs().rtpc_parameter_id();
        const bool is_default_table =
            !param_field || !param_field->formatter() || param_field->formatter()->lookup_table() == &rtpc_table;
        if (plugin_sync) {
            rtpc.param = std::to_string(rtpc.param_id);
        } else if (is_default_table) {
            if (auto bypass = bypass_fx_parameter_name(root, rtpc.param_id)) {
                rtpc.param = std::move(*bypass);
            } else {
                rtpc.param = lut_name(param_field, rtpc.param_id, rtpc_table);
            }
        } else {
            rtpc.param = lut_name(param_field, rtpc.param_id, rtpc_table);
        }
        rtpc.accumulation = item.integer_or("rtpcAccum", 0);
        if (item.field("rtpcAccum")) {
            rtpc.accumulation_name = item.node()->root().defs().rtpc_accum().find(rtpc.accumulation).value_or("");
        }
        rtpc.curve_id = item.integer_or("rtpcCurveID", 0);
        rtpc.curve = read_curve(item);
        rtpc.index = rtpcs.size();
        rtpcs.push_back(std::move(rtpc));
    }
    return rtpcs;
}

std::optional<bool> read_maximum_filter_accumulation(const NodeView& global_settings) {
    const auto behavior = global_settings.integer_or("uFilterBehavior", -1);
    if (behavior == 0 || behavior == 1) {
        return behavior == 1;
    }
    return std::nullopt;
}

std::vector<SwitchOnParameter> read_switch_parameters(const NodeView& global_settings) {
    std::vector<SwitchOnParameter> groups;
    for (const NodeView& item : global_settings.list("pItems").items()) {
        SwitchOnParameter group;
        group.group_id = item.integer_or("SwitchGroupID", 0);
        group.control_id = item.integer_or("rtpcID", 0);
        group.source = read_rtpc_source(item);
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
            if (node.node()->root().version() == 135) {
                curve.curve.bank_version = 135;
            }
            curve.curve.scaling = static_cast<CurveScaling>(node.integer_or("eCurveScaling", 0));
            curve.curve.points = read_points(node.list("aPoints"), curve.curve.scaling);
            curves.push_back(std::move(curve));
        }
    }
    return curves;
}

}  // namespace wq
