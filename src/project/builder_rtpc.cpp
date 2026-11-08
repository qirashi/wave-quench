#include "core/blend.hpp"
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
    apply_rtpcs(read_rtpcs(initial_rtpc), out);
}

void ProjectBuilder::apply_rtpcs(const std::vector<Rtpc>& rtpcs, WwiseObject& out) {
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
                     rtpc_xml(rtpc, *control, curve_flags(rtpc.curve.scaling, target->filter), key, i));
        ++report_.rtpcs;
    }
}

// <RTPC ShortID=curve id>: the game parameter as ControlInput, then the curve.
// Its GUID keeps the order of the bank's list.
XmlElement ProjectBuilder::rtpc_xml(const Rtpc& rtpc, const ObjectRef& control, std::int64_t flags,
                                    const std::string& key, std::size_t index) const {
    WwiseObject out("RTPC", "", Guid::ranked(key, static_cast<std::uint16_t>(index)),
                    static_cast<std::uint32_t>(rtpc.curve_id));
    out.reference("ControlInput", control);
    out.section("Curve") = curve_xml(rtpc.curve, "", flags, Guid::from_key(key + ":curve"));
    return out.to_xml();
}

// <BlendTrackList> of a blend container: per track the crossfade game
// parameter, the RTPCs of the track and the crossfade boxes of its children.
void ProjectBuilder::apply_blend_tracks(std::int64_t id, const NodeView& initial, WwiseObject& out) {
    XmlElement list("BlendTrackList");
    for (const BlendTrack& track : read_blend_tracks(initial)) {
        list.add(blend_track(id, track).to_xml());
        ++report_.blend_tracks;
    }
    if (list.has_children()) {
        out.section("BlendTrackList") = std::move(list);
    }
}

WwiseObject ProjectBuilder::blend_track(std::int64_t container, const BlendTrack& track) {
    WwiseObject out("BlendTrack", std::to_string(track.id), Guid::from_key(std::format("blend:{}", track.id)),
                    static_cast<std::uint32_t>(track.id));
    apply_rtpcs(track.rtpcs, out);
    if (track.control_id != 0) {
        if (track.source != RtpcSource::GameParameter) {
            note("Кроссфейд дорожек Blend от модуляторов не перенесён (дорожек)");
        } else if (const std::optional<ObjectRef> control = game_param_ref(track.control_id)) {
            out.set("EnableCrossFading", PropType::Bool, true);
            out.reference("LayerCrossFadeControlInput", *control);
        } else {
            note("Кроссфейд дорожек Blend от неизвестного игрового параметра не перенесён (дорожек)");
        }
    }
    XmlElement assocs("BlendTrackAssocList");
    for (const BlendChild& child : track.children) {
        const std::optional<ObjectRef> ref = child_ref(container, child.child_id);
        if (!ref) {
            continue;
        }
        const ObjectRef item{ref->name, ref->id, std::nullopt};
        const std::vector<CrossfadeBox> boxes = crossfade_boxes(child.crossfade);
        if (boxes.empty()) {
            assocs.add("BlendTrackAssoc").add(object_ref(item, "ItemRef"));
        }
        // A child placed several times on the track has one curve in the bank.
        for (const CrossfadeBox& box : boxes) {
            XmlElement& assoc = assocs.add("BlendTrackAssoc");
            assoc.add(object_ref(item, "ItemRef"));
            assoc.add(crossfading_xml(box));
        }
    }
    if (assocs.has_children()) {  // Wwise refuses to load an empty list
        out.section("BlendTrackAssocList") = std::move(assocs);
    }
    return out;
}

}  // namespace wwtools::project
