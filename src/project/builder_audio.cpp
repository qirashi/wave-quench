#include "core/node_text.h"
#include "core/paths.h"
#include "project/project_builder.h"
#include "project/property_rules.h"

#include <wwiser/hierarchy.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <utility>

// The Actor-Mixer Hierarchy: sounds, containers and actor-mixers, one work
// unit per bank for the objects whose parent isn't exported.

namespace wq::project {
namespace {

std::string_view project_type(std::string_view bank_type, ProjectVersion version) {
    if (bank_type == "CAkSound") return "Sound";
    if (bank_type == "CAkRanSeqCntr") return "RandomSequenceContainer";
    if (bank_type == "CAkSwitchCntr") return "SwitchContainer";
    if (bank_type == "CAkLayerCntr") return "BlendContainer";
    if (bank_type == "CAkMusicTrack") return "MusicTrack";
    if (bank_type == "CAkMusicSegment") return "MusicSegment";
    if (bank_type == "CAkMusicRanSeqCntr") return "MusicPlaylistContainer";
    if (bank_type == "CAkMusicSwitchCntr") return "MusicSwitchContainer";
    return has_unified_schema(version) ? "PropertyContainer" : "ActorMixer";
}

// Music lives in its own hierarchy before Wwise 2025.1; 2025.1+ unifies both under Containers.
const Category& hierarchy_of(const wwiser::Object& obj, ProjectVersion version) {
    return audio_category(version, is_music_type(obj.name()));
}

// One order that keeps the order of every list (a topological sort; ties in
// order of first appearance). Items of a cycle keep their first appearance.
std::vector<std::int64_t> merge_orders(const std::vector<std::vector<std::int64_t>>& lists) {
    std::vector<std::int64_t> items;
    std::map<std::int64_t, std::set<std::int64_t>> before;  // item -> items that must come first
    for (const auto& list : lists) {
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (std::ranges::find(items, list[i]) == items.end()) {
                items.push_back(list[i]);
            }
            if (i > 0 && list[i - 1] != list[i]) {
                before[list[i]].insert(list[i - 1]);
            }
        }
    }
    std::vector<std::int64_t> order;
    while (order.size() < items.size()) {
        const auto ready = [&](std::int64_t item) {
            return std::ranges::find(order, item) == order.end() &&
                   std::ranges::all_of(before[item], [&](std::int64_t first) {
                       return std::ranges::find(order, first) != order.end();
                   });
        };
        auto next = std::ranges::find_if(items, ready);
        if (next == items.end()) {  // a cycle
            next = std::ranges::find_if(items, [&](std::int64_t item) { return std::ranges::find(order, item) == order.end(); });
        }
        order.push_back(*next);
    }
    return order;
}

// Language of voices whose bank and .wem name none.
constexpr std::string_view kFallbackLanguage = "English(US)";

// MakeUpGain of an audio object in its bank (dB).
double make_up_gain(const wwiser::Object& obj) {
    const NodeView params = node_base(obj).object("NodeInitialParams");
    for (const BankProp& prop : bank_props(params)) {
        if (prop.name == "MakeUpGain") {
            return prop.value;
        }
    }
    return 0;
}

}  // namespace

// A random offset (Randomizer) of a property; a missing property gets `value`.
void set_random(ProjectObject& out, const std::string& name, PropType type, PropValue value, double min, double max) {
    const Modifier modifier{Guid::from_key(std::format("modifier:{}:{}", out.id().text(), name)), min, max};
    out.set_modifier(name, type, value, false, modifier);
}

// ------------------------------------------------------------------ identities

// The authoring tool writes the children of a blend track in GUID order. The tracks of a
// container list their children in one order (the GUIDs of the original
// project); it's restored from all tracks and kept in the GUIDs.
void ProjectBuilder::rank_blend_children() {
    for (const wwiser::Object* obj : audio_objects_) {
        if (obj->name() != "CAkLayerCntr") {
            continue;
        }
        std::vector<std::vector<std::int64_t>> lists;
        for (const BlendTrack& track : read_blend_tracks(initial_values(*obj))) {
            std::vector<std::int64_t>& list = lists.emplace_back();
            for (const BlendChild& child : track.children) {
                list.push_back(child.child_id);
            }
        }
        const std::vector<std::int64_t> order = merge_orders(lists);
        for (std::size_t i = 0; i < order.size(); ++i) {
            blend_ranks_[order[i]] = static_cast<std::uint16_t>(i);
        }
    }
}

void ProjectBuilder::assign_audio_identities() {
    rank_blend_children();
    for (const wwiser::Object* obj : audio_objects_) {
        const std::int64_t id = id_of(*obj);
        const auto parent = node_base(*obj).integer_or("DirectParentID", 0);
        if (parent != id && audio_ids_.contains(parent)) {
            parent_[id] = parent;
        }
    }
    // Children in playlist order (the authoring tool writes the playlist of a random
    // container and the settings of a switch container in the order of its
    // children), then in the order of the parent's list, then the ones only
    // other banks know about.
    for (const wwiser::Object* obj : audio_objects_) {
        const std::int64_t id = id_of(*obj);
        const NodeView initial = initial_values(*obj);
        std::vector<std::int64_t> order;
        for (const NodeView& item : initial.object("CAkPlayList").list("pItems").items()) {
            order.push_back(item.integer_or("ulPlayID", 0));
        }
        for (const NodeView& params : initial.list("rParams").items()) {
            order.push_back(params.integer_or("ulNodeID", 0));
        }
        for (const std::int64_t child : initial.object("Children").integers("ulChildID")) {
            order.push_back(child);
        }
        for (const std::int64_t child : order) {
            const auto it = parent_.find(child);
            auto& list = children_[id];
            if (it != parent_.end() && it->second == id && std::ranges::find(list, child) == list.end()) {
                list.push_back(child);
            }
        }
    }
    for (const wwiser::Object* obj : audio_objects_) {
        const std::int64_t id = id_of(*obj);
        if (const auto it = parent_.find(id); it != parent_.end()) {
            auto& list = children_[it->second];
            if (std::ranges::find(list, id) == list.end()) {
                list.push_back(id);
            }
        }
    }

    std::unordered_map<std::string, NameScope> roots_by_unit;
    std::function<void(std::int64_t, const Guid&, NameScope&)> assign = [&](std::int64_t id, const Guid& unit,
                                                                          NameScope& scope) {
        if (audio_.contains(id)) {
            return;  // a cycle in the parents
        }
        const std::string key = std::format("audio:{}", id);
        const auto rank = blend_ranks_.find(id);
        auto name = object_name(id);
        if (name == std::to_string(id)) {
            if (const auto* object = workspace_.hierarchy().object(id)) {
                if (auto stem = sound_source_name(*object); !stem.empty()) {
                    name = std::move(stem);
                }
            }
        }
        audio_[id] = {scope.take(name, id),
                      rank == blend_ranks_.end() ? Guid::from_key(key) : Guid::ranked(key, rank->second), unit};
        NameScope children_scope;
        for (const std::int64_t child : children_[id]) {
            assign(child, unit, children_scope);
        }
    };
    for (const wwiser::Object* obj : audio_objects_) {
        const std::int64_t id = id_of(*obj);
        if (parent_.contains(id)) {
            continue;
        }
        const std::string bank = obj->root().bank_name();
        const Category& category = hierarchy_of(*obj, options_.version);
        assign(id, work_unit_id(category, bank), roots_by_unit[std::format("{}/{}", category.folder, bank)]);
    }

    collect_voices();
}

// Each language bank has its own copy of a voice sound, often playing another
// .wem: one source per language, from the copy of that language.
void ProjectBuilder::collect_voices() {
    for (const wwiser::Root* bank : workspace_.roots()) {
        const std::string bank_language = language_name(*bank);
        const std::string fallback = bank_language == "SFX" ? std::string(kFallbackLanguage) : bank_language;
        for (const wwiser::Object* item : wwiser::hirc_items(*bank)) {
            if (item->name() != "CAkSound") {
                continue;
            }
            const std::int64_t id = id_of(*item);
            const wwiser::Object* canonical = workspace_.hierarchy().object(id);
            for (const wwiser::MediaRef& source : wwiser::Hierarchy::sources(*item)) {
                if (!source.language_specific || canonical == nullptr) {
                    continue;
                }
                // The make-up gain of a language version is the sound's plus its source's.
                const double offset = make_up_gain(*item) - make_up_gain(*canonical);
                add_voice(id, {std::string(), source.source_id, offset}, fallback);
            }
        }
    }
}

void ProjectBuilder::add_voice(std::int64_t sound_id, const VoiceSource& voice, const std::string& fallback) {
    std::vector<VoiceSource>& voices = voices_[sound_id];
    for (std::string& language : voice_languages(voice.media_id, fallback)) {
        if (std::ranges::find(model_.languages, language) == model_.languages.end()) {
            model_.languages.push_back(language);
        }
        const bool known = std::ranges::any_of(voices, [&](const VoiceSource& v) { return v.language == language; });
        if (!known) {
            voices.push_back({std::move(language), voice.media_id, voice.volume_offset});
        }
    }
}

std::optional<ObjectRef> ProjectBuilder::audio_ref(std::int64_t id) const {
    const auto it = audio_.find(id);
    return it == audio_.end() ? std::nullopt : std::optional(it->second.ref());
}

std::optional<ObjectRef> ProjectBuilder::child_ref(std::int64_t parent, std::int64_t child) const {
    const auto it = parent_.find(child);
    return it != parent_.end() && it->second == parent ? audio_ref(child) : std::nullopt;
}

// ------------------------------------------------------------------ objects

void ProjectBuilder::build_actor_mixer() {
    for (const wwiser::Object* obj : audio_objects_) {
        const std::int64_t id = id_of(*obj);
        if (!parent_.contains(id) && audio_.contains(id)) {
            work_unit(hierarchy_of(*obj, options_.version), obj->root().bank_name())
                .objects.push_back(audio_object(*obj, 0));
        }
    }
}

ProjectObject ProjectBuilder::audio_object(const wwiser::Object& obj, int depth,
                                           const std::optional<ObjectRef>& inherited_bus) {
    const std::int64_t id = id_of(obj);
    const Identity& identity = audio_.at(id);
    const std::string_view type = obj.name();
    ProjectObject out(std::string(project_type(type, options_.version)), identity.name, identity.id,
                      static_cast<std::uint32_t>(id));

    const NodeView initial = initial_values(obj);
    const NodeView base = node_base(obj);
    const std::vector<Rtpc> rtpcs = read_rtpcs(base.object("InitialRTPC"));
    apply_node_base(base, rtpcs, out, id);
    std::vector<Rtpc> own;
    std::ranges::copy_if(rtpcs, std::back_inserter(own),
                         [](const Rtpc& rtpc) { return !panner_parameter(rtpc.param_id, rtpc.param); });
    apply_rtpcs(own, out, object_parameter);
    apply_states(base.object("StateChunk"), out);
    if (const auto weight = weights_.find(id); weight != weights_.end()) {
        set_real(out, "Weight", weight->second, true);
    }

    if (!parent_.contains(id)) {
        // The authoring tool gives every top-level object these two references.
        if (!out.has_reference("OutputBus") && master_bus_) {
            out.reference("OutputBus", master_bus_->ref());
        }
        if (!out.has_reference("Conversion")) {
            if (const auto ref = conversion_ref(4)) {
                out.reference("Conversion", *ref);
            }
        }
    }

    std::optional<ObjectRef> output_bus;
    if (has_modern_schema(options_.version)) {
        output_bus = bus_ref(base.integer_or("OverrideBusId", 0));
        if (!output_bus) {
            output_bus = inherited_bus;
        }
        if (!output_bus && master_bus_) {
            output_bus = master_bus_->ref();
        }
        if (output_bus && !out.has_reference("OutputBus")) {
            // Write the effective routing without changing OverrideOutput.
            out.reference("OutputBus", *output_bus);
        }
    }

    if (type == "CAkSound") {
        apply_sound(obj, initial, out);
        ++report_.sounds;
    } else if (is_music_type(type)) {
        apply_music(obj, initial, out);
        ++report_.music;
    } else {
        ++report_.containers;
    }
    if (type == "CAkRanSeqCntr") {
        apply_random_sequence(id, initial, out);
    } else if (type == "CAkSwitchCntr") {
        apply_switch(id, initial, out);
    } else if (type == "CAkLayerCntr") {
        if (initial.integer_or("bIsContinuousValidation", 0) != 0) {
            set_int(out, "BlendBehavior", PropType::Int16, 1);
        }
        apply_blend_tracks(id, initial, out);
    }

    for (const std::int64_t child : children_[id]) {
        if (const wwiser::Object* child_obj = workspace_.hierarchy().object(child); child_obj && depth < 64) {
            out.add_child(audio_object(*child_obj, depth + 1, output_bus));
        }
    }
    return out;
}

void ProjectBuilder::apply_node_base(const NodeView& base, const std::vector<Rtpc>& rtpcs, ProjectObject& out,
                                     std::int64_t id) {
    const bool top_level = !parent_.contains(id);
    const NodeView params = base.object("NodeInitialParams");
    apply_props(params, out, PropOwner::Audio, out.type() == "Sound");
    for (const BankRange& range : bank_ranges(params)) {
        if (range.name == "Loop") {  // a random number of loops of a sound
            set_random(out, "LoopCount", PropType::Int32, std::int64_t{2}, range.min, range.max);
            continue;
        }
        const PropertyInfo* info = exported_property(range.name);
        if (!info) {
            note(Text::ExportRandomizerNotCarried, range.name);
            continue;
        }
        const ProjectProperty& project = info->project;
        const Modifier modifier{Guid::from_key(std::format("modifier:{}:{}", out.id().text(), project.name)),
                                range.min, range.max};
        const double fallback = info->default_for(PropOwner::Audio);
        const PropValue value = project.type == PropType::Real64 ? PropValue(fallback)
                                                                 : PropValue(static_cast<std::int64_t>(fallback));
        out.set_modifier(std::string(project.name), project.type, value, project.linked, modifier);
    }

    const NodeView priority = bit_fields(base, "byBitVector");
    if (priority.integer_or("bPriorityOverrideParent", 0) != 0) {
        set_flag(out, "OverridePriority", true);
    }
    if (priority.integer_or("bPriorityApplyDistFactor", 0) != 0) {
        set_flag(out, "PriorityDistanceFactor", true);
    }

    const NodeView fx = base.object("NodeInitialFxParams");
    if (fx.integer_or("bIsOverrideParentFX", 0) != 0) {
        set_flag(out, "OverrideEffect", true);
    }
    apply_effects(fx, out);

    if (const auto bus = base.integer_or("OverrideBusId", 0); bus != 0) {
        if (const auto ref = bus_ref(bus)) {
            out.reference("OutputBus", *ref);
            if (!top_level) {
                set_flag(out, "OverrideOutput", true);
            }
        } else {
            note(Text::ExportOutputBusNotFound);
        }
    }

    apply_positioning(base.object("PositioningParams"), params, rtpcs, out, id);
    apply_aux(base.object("AuxParams"), out);
    apply_advanced(base.object("AdvSettingsParams"), out);
}

void ProjectBuilder::apply_props(const NodeView& params, ProjectObject& out, PropOwner owner, bool is_sound) {
    for (const BankProp& prop : bank_props(params)) {
        if (const PropertyInfo* info = exported_property(prop.name)) {
            if (prop.value == info->default_for(owner)) {
                continue;
            }
            const ProjectProperty& project = info->project;
            if (project.type == PropType::Real64) {
                set_real(out, std::string(project.name), prop.value, project.linked);
            } else {
                set_int(out, std::string(project.name), project.type, std::llround(prop.value), project.linked);
            }
        } else if (prop.name == "Loop") {
            if (is_sound) {
                set_flag(out, "IsLoopingEnabled", true);
                if (prop.value != 0) {  // 0 is infinite, the default
                    set_flag(out, "IsLoopingInfinite", false);
                    set_int(out, "LoopCount", PropType::Int32, std::llround(prop.value));
                }
            }
        } else if (prop.name == "PAN_LR" || prop.name == "PAN_FR") {
            continue;  // the 2D panner, written with the positioning
        } else if (prop.name == "AttenuationID") {
            if (const auto ref = attenuation_ref(std::llround(prop.value))) {
                out.reference("Attenuation", *ref);
            }
        } else if (prop.name == "AttenuationDistanceScaling" && options_.version >= ProjectVersion::Wwise2024_1) {
            if (prop.value != 1) {
                out.set("AttenuationDistanceScaling", PropType::Real32, prop.value, true);
            }
        } else if (prop.name == "OutputBusHSF" && has_unified_schema(options_.version)) {
            if (prop.value != 0) {
                set_real(out, "OutputBusDualshelf", prop.value, true);
            }
        } else if (prop.name == "GameAuxSendHSF" && has_unified_schema(options_.version)) {
            if (prop.value != 0) {
                set_real(out, "GameAuxSendDSF", prop.value, true);
            }
        } else if (prop.name == "HDRBusGameParam") {
            // Recover the ID from the raw bits of the union's float representation.
            const auto id = std::bit_cast<std::uint32_t>(static_cast<float>(prop.value));
            if (const auto ref = game_param_ref(id)) {
                out.reference("HdrPeakOutputGameParameter", *ref);
            } else {
                note(Text::ExportPropertyNotCarried, prop.name);
            }
        } else {
            note(Text::ExportPropertyNotCarried, prop.name);
        }
    }
}


}  // namespace wq::project
