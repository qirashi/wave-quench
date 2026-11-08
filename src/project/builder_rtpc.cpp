#include "core/rtpc.hpp"
#include "project/curves.hpp"
#include "project/project_builder.hpp"
#include "project/property_rules.hpp"

#include <format>
#include <optional>
#include <string>
#include <vector>

namespace wwtools::project {
namespace {

// The property an RTPC parameter drives.
struct RtpcTarget {
    std::string name;
    PropType type;
    bool linked;
    bool filter;  // LPF/HPF: its curve has the filter flag
};

bool is_filter(std::string_view wwise_name) {
    return wwise_name.find("pass") != std::string_view::npos || wwise_name.find("LPF") != std::string_view::npos ||
           wwise_name.find("HPF") != std::string_view::npos;
}

std::optional<RtpcTarget> rtpc_target(std::string_view param) {
    if (const PropertyRule* rule = property_rule(param)) {
        return RtpcTarget{std::string(rule->wwise), rule->type, rule->linked, is_filter(rule->wwise)};
    }
    // Not an AkPropID: the RTPC table has its own entries.
    if (param == "PlayMechanismSpecialTransitionsValue") {
        return RtpcTarget{std::string(param), PropType::Real64, false, false};
    }
    return std::nullopt;
}

}  // namespace

void ProjectBuilder::apply_rtpcs(const NodeView& initial_rtpc, WwiseObject& out) {
    const std::vector<Rtpc> rtpcs = read_rtpcs(initial_rtpc);
    for (std::size_t i = 0; i < rtpcs.size(); ++i) {
        const Rtpc& rtpc = rtpcs[i];
        if (rtpc.source != RtpcSource::GameParameter) {
            note("Кривые RTPC от модуляторов не перенесены (кривых)");
            continue;
        }
        const std::optional<RtpcTarget> target = rtpc_target(rtpc.param);
        if (!target) {
            note(std::format("Кривые RTPC свойства {} не перенесены (кривых)", rtpc.param));
            continue;
        }
        const std::optional<ObjectRef> control = game_param_ref(rtpc.control_id);
        if (!control) {
            note("Кривые RTPC неизвестного игрового параметра не перенесены (кривых)");
            continue;
        }
        const std::string key = std::format("rtpc:{}:{}", out.id().text(), i);
        out.add_rtpc(target->name, target->type, target->linked,
                     rtpc_xml(rtpc, *control, curve_flags(rtpc.curve.scaling, target->filter), key));
        ++report_.rtpcs;
    }
}

// <RTPC ShortID=curve id>: the game parameter as ControlInput, then the curve.
XmlElement ProjectBuilder::rtpc_xml(const Rtpc& rtpc, const ObjectRef& control, std::int64_t flags,
                                    const std::string& key) const {
    WwiseObject out("RTPC", "", Guid::from_key(key), static_cast<std::uint32_t>(rtpc.curve_id));
    out.reference("ControlInput", control);
    out.section("Curve") = curve_xml(rtpc.curve, "", flags, Guid::from_key(key + ":curve"));
    return out.to_xml();
}

}  // namespace wwtools::project
