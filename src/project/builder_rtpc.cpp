#include "core/blend.h"
#include "core/rtpc.h"
#include "project/curves.h"
#include "project/project_builder.h"
#include "project/property_rules.h"

#include <array>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// RTPC curves of objects and busses, and the tracks of blend containers.

namespace wq::project {
namespace {

std::optional<ObjectRef> midi_param_ref(std::int64_t id) {
    constexpr std::int64_t cc_count = 128;
    constexpr std::array<std::string_view, 5> note_parameters{
        "MIDI note velocity", "MIDI note aftertouch", "MIDI pitch bend", "MIDI note frequency", "MIDI note number",
    };
    if (id < 1 || id > cc_count + static_cast<std::int64_t>(note_parameters.size())) {
        return std::nullopt;
    }

    // Wwise 2019.2 and 2023.1 use the same built-in GUIDs, starting with CC #0 at bank ID 1.
    const auto guid = Guid::parse(std::format("{{{:08X}-04FA-4149-A36B-37B8A1F2B642}}", 0xB618CBBD + id - 1));
    const std::string name = id <= cc_count ? std::format("CC #{}", id - 1)
                                            : std::string(note_parameters[static_cast<std::size_t>(id - cc_count - 1)]);
    return ObjectRef{name, guid.value(), std::nullopt};
}

}  // namespace

void ProjectBuilder::apply_rtpcs(const NodeView& initial_rtpc, ProjectObject& out) {
    apply_rtpcs(read_rtpcs(initial_rtpc), out, object_parameter);
}

void ProjectBuilder::apply_rtpcs(const std::vector<Rtpc>& rtpcs, ProjectObject& out, const PropertyResolver& resolve) {
    for (const Rtpc& rtpc : rtpcs) {
        const std::optional<ParameterProperty> target = resolve(rtpc.param_id, rtpc.param);
        if (!target) {
            note(Text::ExportRtpcCurvesNotCarried, rtpc.param);
            continue;
        }
        const std::optional<ObjectRef> control = rtpc_control(rtpc, Text::ExportRtpcCurves);
        if (!control) {
            continue;
        }
        // The authoring tool writes an object's RTPCs (with its Panner's) in GUID order:
        // the GUID keeps the place in the bank's list.
        const std::string key = std::format("rtpc:{}:{}", out.id().text(), rtpc.index);
        out.add_rtpc(target->name, target->type, target->linked,
                     rtpc_xml(rtpc, *control, curve_flags(rtpc.curve.scaling, target->filter), key, rtpc.index));
        ++report_.rtpcs;
    }
}

std::optional<ObjectRef> ProjectBuilder::rtpc_control(const Rtpc& rtpc, Text what) {
    switch (rtpc.source) {
        case RtpcSource::GameParameter:
            if (auto control = game_param_ref(rtpc.control_id)) {
                return control;
            }
            note(Text::ExportUnknownParameter, localized(what));
            return std::nullopt;
        case RtpcSource::Modulator:
            if (auto control = modulator_ref(rtpc.control_id)) {
                return control;
            }
            note(Text::ExportMissingModulator, localized(what));
            return std::nullopt;
        case RtpcSource::MidiParameter:
            if (auto control = midi_param_ref(rtpc.control_id)) {
                return control;
            }
            note(Text::ExportUnknownMidiParameter, localized(what), std::to_string(rtpc.control_id));
            return std::nullopt;
        case RtpcSource::Switch:
        case RtpcSource::State:
        case RtpcSource::Unknown: break;
    }
    note(Text::ExportRtpcCurvesNotCarried, rtpc.param);
    return std::nullopt;
}

// <RTPC ShortID=curve id>: ControlInput followed by the curve.
// Its GUID keeps the order of the bank's list.
XmlElement ProjectBuilder::rtpc_xml(const Rtpc& rtpc, const ObjectRef& control, std::int64_t flags,
                                    const std::string& key, std::size_t index) const {
    ProjectObject out("RTPC", "", Guid::ranked(key, static_cast<std::uint16_t>(index)),
                    static_cast<std::uint32_t>(rtpc.curve_id));
    out.reference("ControlInput", control);
    out.section("Curve") = curve_xml(rtpc.curve, "", flags, Guid::from_key(key + ":curve"));
    return out.to_xml();
}

// <BlendTrackList> of a blend container: per track the crossfade game
// parameter, the RTPCs of the track and the crossfade boxes of its children.
void ProjectBuilder::apply_blend_tracks(std::int64_t id, const NodeView& initial, ProjectObject& out) {
    XmlElement list("BlendTrackList");
    for (const BlendTrack& track : read_blend_tracks(initial)) {
        list.add(blend_track(id, track).to_xml());
        ++report_.blend_tracks;
    }
    if (list.has_children()) {
        out.section("BlendTrackList") = std::move(list);
    }
}

ProjectObject ProjectBuilder::blend_track(std::int64_t container, const BlendTrack& track) {
    ProjectObject out("BlendTrack", std::to_string(track.id), Guid::from_key(std::format("blend:{}", track.id)),
                    static_cast<std::uint32_t>(track.id));
    apply_rtpcs(track.rtpcs, out, object_parameter);
    if (track.control_id != 0) {
        if (track.source != RtpcSource::GameParameter) {
            note(Text::ExportBlendModulators);
        } else if (const std::optional<ObjectRef> control = game_param_ref(track.control_id)) {
            out.set("EnableCrossFading", PropType::Bool, true);
            out.reference("LayerCrossFadeControlInput", *control);
        } else {
            note(Text::ExportBlendUnknownParameter);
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
    if (assocs.has_children()) {  // the authoring tool refuses to load an empty list
        out.section("BlendTrackAssocList") = std::move(assocs);
    }
    return out;
}

}  // namespace wq::project
