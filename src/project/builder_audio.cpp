#include "core/media.hpp"
#include "core/paths.hpp"
#include "core/wem_info.hpp"
#include "project/project_builder.hpp"
#include "project/property_rules.hpp"

#include <wwiser/hierarchy.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <span>
#include <utility>

// The Actor-Mixer Hierarchy: sounds, containers and actor-mixers, one work
// unit per bank for the objects whose parent isn't exported.

namespace wwtools::project {
namespace {

NodeView initial_values(const wwiser::Object& obj) {
    const std::vector<NodeView> objects = NodeView(&obj).items();
    return objects.empty() ? NodeView() : objects.front();
}

std::string_view wwise_type(std::string_view bank_type) {
    if (bank_type == "CAkSound") return "Sound";
    if (bank_type == "CAkRanSeqCntr") return "RandomSequenceContainer";
    if (bank_type == "CAkSwitchCntr") return "SwitchContainer";
    if (bank_type == "CAkLayerCntr") return "BlendContainer";
    if (bank_type == "CAkMusicTrack") return "MusicTrack";
    if (bank_type == "CAkMusicSegment") return "MusicSegment";
    if (bank_type == "CAkMusicRanSeqCntr") return "MusicPlaylistContainer";
    if (bank_type == "CAkMusicSwitchCntr") return "MusicSwitchContainer";
    return "ActorMixer";
}

// Music lives in its own hierarchy.
const Category& hierarchy_of(const wwiser::Object& obj) {
    return is_music_type(obj.name()) ? kInteractiveMusic : kActorMixer;
}

std::int64_t std_id(const wwiser::Object& obj) {
    return wwiser::Hierarchy::id(obj).value_or(0);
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

// Subfields of a bit field ("uBitsPositioning/ePannerType").
NodeView bit_fields(const NodeView& owner, std::string_view field, int nth = 0) {
    return NodeView(owner.field(field, nth));
}

void set_flag(WwiseObject& out, std::string name, bool value, bool linked = false) {
    out.set(std::move(name), PropType::Bool, value, linked);
}

void set_int(WwiseObject& out, std::string name, PropType type, std::int64_t value, bool linked = false) {
    out.set(std::move(name), type, value, linked);
}

void set_real(WwiseObject& out, std::string name, double value, bool linked = false) {
    out.set(std::move(name), PropType::Real64, value, linked);
}

// Language of voices whose bank and .wem name none.
constexpr std::string_view kFallbackLanguage = "English(US)";

// A parameter of a source plugin: the bank field (in `SourcePluginInfo::params`)
// and the Real32 property of the plugin XML with its default.
struct SourceParam {
    std::string_view field;
    std::string_view property;
    double default_value;
};

constexpr SourceParam kSilenceParams[] = {
    {"fDuration", "Length", 1},
    {"fRandomizedLengthMinus", "LengthMin", 0},
    {"fRandomizedLengthPlus", "LengthMax", 0},
};
constexpr SourceParam kAudioInputParams[] = {
    {"fGain", "AudioInputGain", -12},
};

// Source plugins of Wwise 2019.2 by plugin number (company 0, Audiokinetic).
// Plugins without a parameter table keep their defaults.
struct SourcePluginInfo {
    std::int64_t number;
    std::string_view name;
    std::string_view params = {};  // object of the CAkFxCustom with the values
    std::span<const SourceParam> fields = {};
};

constexpr SourcePluginInfo kSourcePlugins[] = {
    {100, "Wwise Sine"},
    {101, "Wwise Silence", "AkFXSrcSilenceParams", kSilenceParams},
    {102, "Wwise Tone Generator"},
    {119, "SoundSeed Air Wind"},
    {120, "SoundSeed Air Woosh"},
    {148, "Wwise Synth One"},
    {200, "Wwise Audio Input", "AkFXSrcAudioInputParams", kAudioInputParams},
};

// Plugin id of a bank: number in the high word, company and type below.
const SourcePluginInfo* source_plugin(std::int64_t plugin_id) {
    const std::int64_t company = (plugin_id & 0xFFFF) >> 4;
    if (company != 0) {
        return nullptr;
    }
    const auto found = std::ranges::find(kSourcePlugins, plugin_id >> 16, &SourcePluginInfo::number);
    return found == std::end(kSourcePlugins) ? nullptr : &*found;
}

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

// A random offset (Randomizer) of a property; a missing property gets `value`.
void set_random(WwiseObject& out, const std::string& name, PropType type, PropValue value, double min, double max) {
    const Modifier modifier{Guid::from_key(std::format("modifier:{}:{}", out.id().text(), name)), min, max};
    out.set_modifier(name, type, value, false, modifier);
}

void set_real32(WwiseObject& out, std::string name, double value) {
    out.set(std::move(name), PropType::Real32, value);
}

// Values of a source plugin as they are in the bank; defaults are left out.
void write_source_params(std::span<const SourceParam> fields, const NodeView& params, WwiseObject& source) {
    for (const SourceParam& param : fields) {
        if (const double value = params.number_or(param.field, param.default_value); value != param.default_value) {
            set_real32(source, std::string(param.property), value);
        }
    }
}

// Playlist transition modes: bank AkTransitionMode -> Wwise PlayMechanismSpecialTransitionsType.
std::int64_t transition_type(std::int64_t bank_mode) {
    switch (bank_mode) {
        case 1: return 0;  // cross-fade (amp)
        case 2: return 4;  // cross-fade (power)
        case 3: return 1;  // delay
        case 4: return 2;  // sample accurate
        case 5: return 3;  // trigger rate
        default: return 0;
    }
}

// Flags of a path point: the first point is marked, the others are 0.
constexpr std::int64_t kFirstPathPointFlags = 12;
constexpr std::int64_t kDefaultPathDuration = 5000;  // ms

// A project coordinate for a bank one: Wwise stores float(float(p) * float(scale)),
// so p is the float near bank / scale that gives the bank value back.
double unscaled(double bank, double scale) {
    if (scale == 1) {
        return bank;
    }
    const auto target = static_cast<float>(bank);
    const auto factor = static_cast<float>(scale);
    const auto start = static_cast<float>(bank / scale);
    constexpr int kSteps = 16;  // ulps tried on each side
    float up = start;
    float down = start;
    for (int i = 0; i <= kSteps; ++i) {
        if (up * factor == target) {
            return up;
        }
        if (down * factor == target) {
            return down;
        }
        up = std::nextafter(up, std::numeric_limits<float>::infinity());
        down = std::nextafter(down, -std::numeric_limits<float>::infinity());
    }
    return bank / scale;
}

// <Path2D>: the bank's height (Y) is the project's ZPos. Times are absolute,
// so LinearTime is off and the points keep their own spacing.
WwiseObject path_object(const AutomationPath& path, std::size_t index, double scale, const Guid& owner) {
    WwiseObject out("Path2D", std::format("Path {}", index + 1),
                    Guid::ranked(std::format("path:{}:{}", owner.text(), index), static_cast<std::uint16_t>(index)));
    std::int64_t time = 0;
    XmlElement points("PointList");
    for (std::size_t i = 0; i < path.vertices.size(); ++i) {
        const PathVertex& vertex = path.vertices[i];
        XmlElement& point = points.add("Point");
        point.add("XPos").text(real_text(unscaled(vertex.x, scale)));
        point.add("YPos").text(real_text(unscaled(vertex.z, scale)));
        point.add("ZPos").text(real_text(unscaled(vertex.y, scale)));
        point.add("Flags").text(std::to_string(i == 0 ? kFirstPathPointFlags : 0));
        point.add("Time").text(std::to_string(time));
        if (i + 1 < path.vertices.size()) {
            time += vertex.duration_ms;
        }
    }
    if (time != kDefaultPathDuration) {
        out.set("Duration", PropType::Uint32, time);
    }
    out.set("LinearTime", PropType::Bool, false);
    for (const auto& [name, range] :
         {std::pair{"RandomX", path.x_range}, std::pair{"RandomY", path.y_range}, std::pair{"RandomZ", path.z_range}}) {
        if (range != 0) {
            out.set(name, PropType::Real64, unscaled(range, scale));
        }
    }
    out.section("PointList") = std::move(points);
    return out;
}

// <Position> of PositioningInfo: how the paths are played, and the paths.
WwiseObject position_object(const PositionAutomation& automation, double scale, const Guid& owner) {
    WwiseObject out("Position", "", Guid::from_key(std::format("position:{}", owner.text())));
    if (automation.random) {
        out.set("PlayMechanismRandomOrSequence", PropType::Int16, std::int64_t{1});
    }
    if (automation.continuous) {
        out.set("PlayMechanismStepOrContinuous", PropType::Int16, std::int64_t{0});
    }
    if (automation.new_path_each_sound) {
        out.set("NewPathForEachSound", PropType::Bool, true);
    }
    if (!automation.looping) {
        out.set("PlayMechanismLoop", PropType::Bool, false);
    }
    if (automation.transition_ms != 1000) {
        out.set("PlayMechanismTransitionTime", PropType::Real64, static_cast<double>(automation.transition_ms) / 1000.0);
    }
    for (std::size_t i = 0; i < automation.paths.size(); ++i) {
        out.add_child(path_object(automation.paths[i], i, scale, owner));
    }
    return out;
}

}  // namespace

// ------------------------------------------------------------------ identities

// Wwise writes the children of a blend track in GUID order. The tracks of a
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
        const std::int64_t id = std_id(*obj);
        const auto parent = node_base(*obj).integer_or("DirectParentID", 0);
        if (parent != id && audio_ids_.contains(parent)) {
            parent_[id] = parent;
        }
    }
    // Children in playlist order (Wwise writes the playlist of a random
    // container and the settings of a switch container in the order of its
    // children), then in the order of the parent's list, then the ones only
    // other banks know about.
    for (const wwiser::Object* obj : audio_objects_) {
        const std::int64_t id = std_id(*obj);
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
        const std::int64_t id = std_id(*obj);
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
        audio_[id] = {scope.take(object_name(id), id),
                      rank == blend_ranks_.end() ? Guid::from_key(key) : Guid::ranked(key, rank->second), unit};
        NameScope children_scope;
        for (const std::int64_t child : children_[id]) {
            assign(child, unit, children_scope);
        }
    };
    for (const wwiser::Object* obj : audio_objects_) {
        const std::int64_t id = std_id(*obj);
        if (parent_.contains(id)) {
            continue;
        }
        const std::string bank = obj->root().bank_name();
        const Category& category = hierarchy_of(*obj);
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
        for (const wwiser::Object* item : hirc_items(*bank)) {
            if (item->name() != "CAkSound") {
                continue;
            }
            const std::int64_t id = std_id(*item);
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
        const std::int64_t id = std_id(*obj);
        if (!parent_.contains(id) && audio_.contains(id)) {
            work_unit(hierarchy_of(*obj), obj->root().bank_name()).objects.push_back(audio_object(*obj, 0));
        }
    }
}

WwiseObject ProjectBuilder::audio_object(const wwiser::Object& obj, int depth) {
    const std::int64_t id = std_id(obj);
    const Identity& identity = audio_.at(id);
    const std::string_view type = obj.name();
    WwiseObject out(std::string(wwise_type(type)), identity.name, identity.id, static_cast<std::uint32_t>(id));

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
        // Wwise gives every top-level object these two references.
        if (!out.has_reference("OutputBus") && master_bus_) {
            out.reference("OutputBus", master_bus_->ref());
        }
        if (!out.has_reference("Conversion")) {
            if (const auto ref = conversion_ref(4)) {
                out.reference("Conversion", *ref);
            }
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
            out.add_child(audio_object(*child_obj, depth + 1));
        }
    }
    return out;
}

void ProjectBuilder::apply_node_base(const NodeView& base, const std::vector<Rtpc>& rtpcs, WwiseObject& out,
                                     std::int64_t id) {
    const bool top_level = !parent_.contains(id);
    const NodeView params = base.object("NodeInitialParams");
    apply_props(params, out, PropOwner::Audio, out.type() == "Sound");
    for (const BankRange& range : bank_ranges(params)) {
        if (range.name == "Loop") {  // a random number of loops of a sound
            set_random(out, "LoopCount", PropType::Int32, std::int64_t{2}, range.min, range.max);
            continue;
        }
        const PropertyRule* rule = property_rule(range.name);
        if (!rule) {
            note(std::format("Случайное отклонение (Randomizer) свойства {} не перенесено", range.name));
            continue;
        }
        const Modifier modifier{Guid::from_key(std::format("modifier:{}:{}", out.id().text(), rule->wwise)),
                                range.min, range.max};
        const double fallback = rule_default(*rule, PropOwner::Audio);
        const PropValue value = rule->type == PropType::Real64 ? PropValue(fallback)
                                                               : PropValue(static_cast<std::int64_t>(fallback));
        out.set_modifier(std::string(rule->wwise), rule->type, value, rule->linked, modifier);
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
    apply_effects(fx, out, true);

    if (const auto bus = base.integer_or("OverrideBusId", 0); bus != 0) {
        if (const auto ref = bus_ref(bus)) {
            out.reference("OutputBus", *ref);
            if (!top_level) {
                set_flag(out, "OverrideOutput", true);
            }
        } else {
            note("Шина вывода не найдена в открытых банках (объектов)");
        }
    }

    apply_positioning(base.object("PositioningParams"), params, rtpcs, out, id);
    apply_aux(base.object("AuxParams"), out);
    apply_advanced(base.object("AdvSettingsParams"), out);
}

void ProjectBuilder::apply_props(const NodeView& params, WwiseObject& out, PropOwner owner, bool is_sound) {
    for (const BankProp& prop : bank_props(params)) {
        if (const PropertyRule* rule = property_rule(prop.name)) {
            if (prop.value == rule_default(*rule, owner)) {
                continue;
            }
            if (rule->type == PropType::Real64) {
                set_real(out, std::string(rule->wwise), prop.value, rule->linked);
            } else {
                set_int(out, std::string(rule->wwise), rule->type, std::llround(prop.value), rule->linked);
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
        } else {
            note(std::format("Свойство {} не перенесено (объектов)", prop.name));
        }
    }
}

void ProjectBuilder::apply_positioning(const NodeView& positioning, const NodeView& params,
                                       const std::vector<Rtpc>& rtpcs, WwiseObject& out, std::int64_t id) {
    const NodeView bits = bit_fields(positioning, "uBitsPositioning");
    const bool own = bits.integer_or("bPositioningInfoOverrideParent", 0) != 0;
    if (own) {
        set_flag(out, "OverridePositioning", true);
    }
    // Without listener relative routing the bank has no 3D settings.
    if (own && bits.integer_or("bHasListenerRelativeRouting", 1) == 0) {
        set_flag(out, "ListenerRelativeRouting", false);
    }
    std::vector<Rtpc> pan_rtpcs;
    std::ranges::copy_if(rtpcs, std::back_inserter(pan_rtpcs),
                         [](const Rtpc& rtpc) { return panner_parameter(rtpc.param_id, rtpc.param).has_value(); });
    const auto panner = bits.integer_or("ePannerType", 0);
    if (panner != 0 || !pan_rtpcs.empty()) {
        // Balance-fade needs its panner object with the 2D position; RTPCs
        // on the 2D position are on that object too.
        if (panner != 0) {
            set_int(out, "SpeakerPanning", PropType::Int16, 1);
        }
        if (panner > 1) {
            note("Тип панорамы, которого нет в Wwise 2019.2, заменён на Balance-Fade (объектов)");
        }
        WwiseObject pan("Panner", "", Guid::from_key(std::format("panner:{}", out.id().text())));
        apply_rtpcs(pan_rtpcs, pan, panner_parameter);
        for (const BankProp& prop : bank_props(params)) {
            if (prop.name == "PAN_LR" && prop.value != 0) {
                pan.set("PanX", PropType::Real64, prop.value);
            } else if (prop.name == "PAN_FR" && prop.value != 0) {
                pan.set("PanY", PropType::Real64, prop.value);
            }
        }
        out.section("PositioningInfo").add(pan.to_xml());
    }
    const NodeView bits_3d = bit_fields(positioning, "uBits3d");
    if (!bits_3d) {
        return;  // inherited, or no listener relative routing: no 3D settings
    }
    if (const auto automation = read_position_automation(positioning)) {
        set_int(out, "3DPosition", PropType::Int16, bits.integer_or("e3DPositionType", 0));
        out.section("PositioningInfo").add(position_object(*automation, path_scale(id), out.id()).to_xml());
        ++report_.paths;
    }
    if (const auto mode = bits_3d.integer_or("eSpatializationMode", 0); mode != 0) {
        set_int(out, "3DSpatialization", PropType::Int16, mode);
    }
    if (bits_3d.integer_or("bEnableAttenuation", 1) == 0) {
        set_flag(out, "EnableAttenuation", false);
    }
    if (bits_3d.integer_or("bHoldEmitterPosAndOrient", 0) != 0) {
        set_flag(out, "HoldEmitterPositionOrientation", true);
    }
    if (bits_3d.integer_or("bHoldListenerOrient", 0) != 0) {
        set_flag(out, "HoldListenerOrientation", true);
    }
    if (bits_3d.integer_or("bEnableDiffraction", 0) != 0) {
        set_flag(out, "EnableDiffraction", true);
    }
}

void ProjectBuilder::apply_aux(const NodeView& aux, WwiseObject& out) {
    // v90+: one byte; bits 0 and 1 aren't named in the library tables.
    const bool old_layout = aux.field("bOverrideGameAuxSends") != nullptr;
    const bool override_game = old_layout ? aux.integer_or("bOverrideGameAuxSends", 0) != 0 : aux.flag("byBitVector", 0);
    const bool use_game = old_layout ? aux.integer_or("bUseGameAuxSends", 0) != 0 : aux.flag("byBitVector", 1);
    const NodeView bits = bit_fields(aux, "byBitVector");
    const bool override_user = old_layout ? aux.integer_or("bOverrideUserAuxSends", 0) != 0
                                          : bits.integer_or("bOverrideUserAuxSends", 0) != 0;
    if (override_game) {
        set_flag(out, "OverrideGameAuxSends", true);
    }
    if (use_game) {
        set_flag(out, "UseGameAuxSends", true);
    }
    if (override_user) {
        set_flag(out, "OverrideUserAuxSends", true);
    }
    if (bits.integer_or("bOverrideReflectionsAuxBus", 0) != 0) {
        set_flag(out, "OverrideEarlyReflections", true);
    }
    const std::vector<std::int64_t> sends = aux.integers("auxID");
    for (std::size_t i = 0; i < sends.size(); ++i) {
        if (sends[i] == 0) {
            continue;
        }
        if (const auto ref = bus_ref(sends[i])) {
            out.reference(std::format("UserAuxSend{}", i), *ref);
        }
    }
    if (const auto reflections = aux.integer_or("reflectionsAuxBus", 0); reflections != 0) {
        if (const auto ref = bus_ref(reflections)) {
            out.reference("ReflectionsAuxSend", *ref);
        }
    }
}

void ProjectBuilder::apply_advanced(const NodeView& advanced, WwiseObject& out) {
    if (!advanced) {
        return;
    }
    const NodeView limits = bit_fields(advanced, "byBitVector", 0);
    if (limits.integer_or("bKillNewest", 0) != 0) {
        set_int(out, "MaxReachedBehavior", PropType::Int16, 1);
    }
    if (limits.integer_or("bUseVirtualBehavior", 0) != 0) {
        set_int(out, "OverLimitBehavior", PropType::Int16, 1);
    }
    if (limits.integer_or("bIgnoreParentMaxNumInst", 0) != 0) {
        set_flag(out, "IgnoreParentMaxSoundInstance", true);
    }
    if (limits.integer_or("bIsVVoicesOptOverrideParent", 0) != 0) {
        set_flag(out, "OverrideVirtualVoice", true);
    }
    // Bit 2 has no name in the library: "Globally" playback limit (checked
    // by building a project with IsGlobalLimit in Wwise 2019.2).
    if (advanced.flag("byBitVector", 2, 0)) {
        set_int(out, "IsGlobalLimit", PropType::Int16, 1);
    }
    if (const auto queue = advanced.integer_or("eVirtualQueueBehavior", 1); queue != 1) {
        set_int(out, "VirtualVoiceQueueBehavior", PropType::Int16, queue);
    }
    if (const auto instances = advanced.integer_or("u16MaxNumInstance", 0); instances > 0) {
        set_flag(out, "UseMaxSoundPerInstance", true, true);
        set_int(out, "MaxSoundPerInstance", PropType::Int16, instances, true);
    }
    if (const auto below = advanced.integer_or("eBelowThresholdBehavior", 0); below != 0) {
        set_int(out, "BelowThresholdBehavior", PropType::Int16, below);
    }
    const NodeView hdr = bit_fields(advanced, "byBitVector", 1);
    if (hdr.integer_or("bOverrideHdrEnvelope", 0) != 0) {
        set_flag(out, "OverrideHdrEnvelope", true);
    }
    if (hdr.integer_or("bOverrideAnalysis", 0) != 0) {
        set_flag(out, "OverrideAnalysis", true);
    }
    if (hdr.integer_or("bNormalizeLoudness", 0) != 0) {
        set_flag(out, "EnableLoudnessNormalization", true);
    }
    if (hdr.integer_or("bEnableEnvelope", 0) != 0) {
        set_flag(out, "HdrEnableEnvelope", true);
    }
}

// ------------------------------------------------------------------ sounds

void ProjectBuilder::apply_sound(const wwiser::Object& obj, const NodeView& initial, WwiseObject& out) {
    const std::vector<wwiser::MediaRef> sources = wwiser::Hierarchy::sources(obj);
    if (sources.empty()) {
        add_plugin_source(initial, out);
        add_active_sources(out);
        return;
    }
    const wwiser::MediaRef& source = sources.front();
    apply_media_settings(source, out);

    const std::int64_t sound_id = std_id(obj);
    // A voice has a source per language, each one active in its language.
    const std::string& bank = obj.root().bank_name();
    if (source.language_specific) {
        set_flag(out, "IsVoice", true);
        if (const auto voices = voices_.find(sound_id); voices != voices_.end()) {
            for (const VoiceSource& voice : voices->second) {
                add_source(out, {sound_id, voice.media_id, voice.language, bank, voice.volume_offset});
            }
            if (voices->second.size() < model_.languages.size()) {
                note("Голоса есть не во всех языках: для остальных Wwise сообщит NoActiveSource (звуков)");
            }
        }
    } else {
        add_source(out, {sound_id, source.source_id, "SFX", bank});
    }
    add_active_sources(out);
}

void ProjectBuilder::apply_media_settings(const wwiser::MediaRef& source, WwiseObject& out) {
    const std::int64_t codec = source.plugin_id >> 16;
    if (codec != 4) {  // Vorbis is the default conversion
        if (const auto ref = conversion_ref(codec)) {
            set_flag(out, "OverrideConversion", true);
            out.reference("Conversion", *ref);
        }
    }
    if (source.storage != wwiser::MediaStorage::Bank) {
        set_flag(out, "IsStreamingEnabled", true, true);
    }
    if (source.storage == wwiser::MediaStorage::Prefetch) {
        set_flag(out, "IsZeroLantency", true, true);
        if (const auto ms = prefetch_ms(NodeView(source.source), source.source_id); ms && *ms != 100) {
            set_int(out, "PreFetchLength", PropType::Int16, *ms, true);
        }
    }
}

void ProjectBuilder::add_active_sources(WwiseObject& sound) {
    if (sound.children().empty()) {
        return;
    }
    XmlElement& active = sound.section("ActiveSourceList");
    for (const WwiseObject& child : sound.children()) {
        XmlElement& ref = active.add(object_ref({child.name(), child.id(), std::nullopt}, "ActiveSource"));
        ref.attr("Platform", "Linked");
    }
}

// A sound playing a plugin (silence, tone...) instead of a .wem: the bank
// source names the CAkFxCustom with the plugin parameters; its id is kept as
// the ShortID of the SourcePlugin.
void ProjectBuilder::add_plugin_source(const NodeView& initial, WwiseObject& sound) {
    const NodeView data = initial.object("AkBankSourceData");
    const std::int64_t plugin_id = data.integer_or("ulPluginID", 0);
    const SourcePluginInfo* plugin = source_plugin(plugin_id);
    if (plugin == nullptr) {
        note(std::format("Источник-плагин {:#010x} не перенесён, звук без источника (звуков)", plugin_id));
        return;
    }
    const std::int64_t fx_id = data.object("AkMediaInformation").integer_or("sourceID", 0);
    WwiseObject source("SourcePlugin", std::string(plugin->name),
                       Guid::from_key(std::format("plugin-source:{}", fx_id)), static_cast<std::uint32_t>(fx_id));
    source.attr("PluginName", std::string(plugin->name));
    source.attr("CompanyID", "0");
    source.attr("PluginID", std::to_string(plugin->number));
    if (plugin->fields.empty()) {
        note(std::format("У источника {} параметры по умолчанию (звуков)", plugin->name));
    } else if (const NodeView params = plugin_params(fx_id, plugin->params)) {
        write_source_params(plugin->fields, params, source);
    } else {
        note(std::format("Параметры источника {} не найдены в банках, они по умолчанию (звуков)", plugin->name));
    }
    source.inner("Language").text("SFX");
    sound.add_child(std::move(source));
}

NodeView ProjectBuilder::plugin_params(std::int64_t fx_id, std::string_view object) const {
    const wwiser::Object* fx = workspace_.hierarchy().object(fx_id);
    return fx != nullptr ? initial_values(*fx).object(object) : NodeView();
}

void ProjectBuilder::add_source(WwiseObject& sound, const SourceSpec& spec) {
    const std::int64_t media_id = spec.media_id;
    const std::string& language = spec.language;
    // One WAV per .wem and language, in the folder of the first bank using it.
    const std::string& folder = media_folder_.try_emplace(media_id, spec.bank_folder).first->second;
    const std::string file = std::format("{}.wav", media_id);

    // A music track has several sources: the key also names the .wem.
    const std::string key = spec.music ? std::format("source:{}:{}:{}:{}", spec.sound_id, language, media_id, spec.copy)
                                       : std::format("source:{}:{}", spec.sound_id, language);
    const std::string name =
        spec.copy == 0 ? std::to_string(media_id) : std::format("{}_{}", media_id, spec.copy + 1);
    WwiseObject source("AudioFileSource", name, Guid::from_key(key));
    if (spec.volume_offset != 0) {
        source.set("VolumeOffset", PropType::Real64, spec.volume_offset, true);
    }
    source.inner("Language").text(language);
    source.inner("AudioFile").text(folder + "\\" + file);
    source.inner("MediaIDList").add("MediaID").attr("ID", std::to_string(media_id));
    sound.add_child(std::move(source));

    const std::filesystem::path relative = language == "SFX"
                                               ? std::filesystem::path("SFX") / folder / file
                                               : std::filesystem::path("Voices") / language / folder / file;
    const bool known = std::ranges::any_of(model_.audio, [&](const AudioFileJob& job) {
        return job.media_id == media_id && job.language == language;
    });
    if (known) {
        return;
    }
    std::optional<MediaLocation> best;
    for (const MediaLocation& location : workspace_.locate_media(media_id)) {
        if (language != "SFX" && media_language(location) != language) {
            continue;
        }
        if (!best || (best->prefetch && !location.prefetch)) {
            best = location;
        }
    }
    model_.audio.push_back({media_id, language, relative, best});
}

std::vector<std::string> ProjectBuilder::voice_languages(std::int64_t media_id, const std::string& fallback) const {
    std::vector<std::string> languages;
    for (const MediaLocation& location : workspace_.locate_media(media_id)) {
        std::string language = media_language(location);
        if (language != "SFX" && std::ranges::find(languages, language) == languages.end()) {
            languages.push_back(std::move(language));
        }
    }
    if (languages.empty()) {
        languages.push_back(fallback);
    }
    return languages;
}

std::optional<std::int64_t> ProjectBuilder::prefetch_ms(const NodeView& source, std::int64_t media_id) const {
    const auto in_memory = source.object("AkMediaInformation").integer("uInMemoryMediaSize");
    const auto copy = workspace_.preferred_copy(media_id);
    if (!in_memory || !copy || copy->prefetch) {
        return std::nullopt;
    }
    const std::vector<std::uint8_t> bytes = workspace_.media_bytes(*copy);
    const auto info = read_wem_info(bytes);
    if (!info || info->bytes_per_second == 0 || *in_memory <= static_cast<std::int64_t>(info->data_offset)) {
        return std::nullopt;
    }
    const double audio_bytes = static_cast<double>(*in_memory - static_cast<std::int64_t>(info->data_offset));
    return static_cast<std::int64_t>(std::ceil(audio_bytes * 1000.0 / info->bytes_per_second));
}

std::optional<double> ProjectBuilder::media_duration_ms(std::int64_t media_id) const {
    const auto copy = workspace_.preferred_copy(media_id);
    if (!copy || copy->prefetch) {
        return std::nullopt;
    }
    const auto info = read_wem_info(workspace_.media_bytes(*copy));
    if (!info || !info->exact_length()) {
        return std::nullopt;
    }
    const auto seconds = info->seconds();
    return seconds ? std::optional(*seconds * 1000.0) : std::nullopt;
}

// ------------------------------------------------------------------ containers

void ProjectBuilder::apply_random_sequence(std::int64_t id, const NodeView& initial, WwiseObject& out) {
    const bool sequence = initial.integer_or("eMode", 0) == 1;
    if (sequence) {
        set_int(out, "RandomOrSequence", PropType::Int16, 0);
    }
    // Kept in sequence mode too: the bank stores the random settings anyway.
    if (initial.integer_or("eRandomMode", 0) == 1) {
        set_int(out, "NormalOrShuffle", PropType::Int16, 0);
    }
    const auto avoid = initial.integer_or("wAvoidRepeatCount", 1);
    if (avoid == 0) {
        set_flag(out, "RandomAvoidRepeating", false);
    } else if (avoid != 1) {
        set_int(out, "RandomAvoidRepeatingCount", PropType::Int32, avoid);
    }

    const auto loops = initial.integer_or("sLoopCount", 1);
    if (loops != 1) {
        set_flag(out, "PlayMechanismLoop", true);
        if (loops > 1) {
            set_int(out, "PlayMechanismInfiniteOrNumberOfLoops", PropType::Int16, 0);
            set_int(out, "PlayMechanismLoopCount", PropType::Int32, loops);
        }
    }
    const auto loop_min = initial.integer_or("sLoopModMin", 0);
    const auto loop_max = initial.integer_or("sLoopModMax", 0);
    if (loop_min != 0 || loop_max != 0) {
        set_random(out, "PlayMechanismLoopCount", PropType::Int32, std::int64_t{2}, static_cast<double>(loop_min),
                   static_cast<double>(loop_max));
    }
    if (const auto mode = initial.integer_or("eTransitionMode", 0); mode != 0) {
        set_flag(out, "PlayMechanismSpecialTransitions", true);
        if (const auto type = transition_type(mode); type != 0) {
            set_int(out, "PlayMechanismSpecialTransitionsType", PropType::Int16, type);
        }
    }
    // Stored even with the transitions off.
    if (const double seconds = initial.number_or("fTransitionTime", 1000) / 1000.0; seconds != 1) {
        set_real(out, "PlayMechanismSpecialTransitionsValue", seconds);
    }
    // Random offset of the transition duration (Randomizer), ms in the bank.
    const double mod_min = initial.number_or("fTransitionTimeModMin", 0) / 1000.0;
    const double mod_max = initial.number_or("fTransitionTimeModMax", 0) / 1000.0;
    if (mod_min != 0 || mod_max != 0) {
        set_random(out, "PlayMechanismSpecialTransitionsValue", PropType::Real64,
                   initial.number_or("fTransitionTime", 1000) / 1000.0, mod_min, mod_max);
    }

    const NodeView bits = bit_fields(initial, "byBitVector");
    if (bits.integer_or("bIsContinuous", 0) != 0) {
        set_int(out, "PlayMechanismStepOrContinuous", PropType::Int16, 0);
    }
    if (bits.integer_or("bIsGlobal", 1) == 0) {
        set_int(out, "GlobalOrPerObject", PropType::Int16, 0);
    }
    if (bits.integer_or("bResetPlayListAtEachPlay", 1) == 0) {
        set_flag(out, "PlayMechanismResetPlaylistEachPlay", false);
    }
    if (bits.integer_or("bIsRestartBackward", 0) != 0) {
        set_int(out, "RestartBeginningOrBackward", PropType::Int16, 0);
    }

    // Random containers keep the playlist too: Wwise writes its order in the bank.
    XmlElement playlist("Playlist");
    for (const NodeView& item : initial.object("CAkPlayList").list("pItems").items()) {
        const std::int64_t child = item.integer_or("ulPlayID", 0);
        const double weight = item.number_or("weight", 50000) / 1000.0;
        if (!sequence && weight != 50) {
            weights_[child] = weight;
        }
        if (const auto ref = child_ref(id, child)) {
            playlist.add(object_ref({ref->name, ref->id, std::nullopt}, "ItemRef"));
        }
    }
    if (playlist.has_children()) {
        out.section("Playlist") = std::move(playlist);
    }
}

void ProjectBuilder::apply_switch(std::int64_t id, const NodeView& initial, WwiseObject& out) {
    const std::int64_t group = initial.integer_or("ulGroupID", 0);
    const bool states = initial.integer_or("eGroupType", 0) == 1;
    auto value_ref = [&](std::int64_t value) { return states ? state_ref(group, value) : switch_ref(group, value); };

    if (const auto ref = group_ref(group, states)) {
        out.reference("SwitchGroupOrStateGroup", *ref);
    }
    if (const auto value = initial.integer_or("ulDefaultSwitch", 0); value != 0) {
        if (const auto ref = value_ref(value)) {
            out.reference("DefaultSwitchOrState", *ref);
        }
    }
    if (initial.integer_or("bIsContinuousValidation", 0) != 0) {
        set_int(out, "SwitchBehavior", PropType::Int16, 1);
    }

    XmlElement& info = out.section("GroupingInfo");
    XmlElement behaviors("GroupingBehaviorList");
    for (const NodeView& params : initial.list("rParams").items()) {
        const auto child = child_ref(id, params.integer_or("ulNodeID", 0));
        if (!child) {
            continue;
        }
        XmlElement& behavior = behaviors.add("GroupingBehavior");
        behavior.add(object_ref({child->name, child->id, std::nullopt}, "ItemRef"));
        std::vector<Property> settings;
        const NodeView first = bit_fields(params, "byBitVector", 0);
        if (first.integer_or("bIsFirstOnly", 0) != 0) {
            settings.push_back({"FirstOccurenceOnly", PropType::Bool, true});
        }
        if (first.integer_or("bContinuePlayback", 0) != 0) {
            settings.push_back({"ContinuePlay", PropType::Bool, true});
        }
        // Bank: 0 play to end, 1 stop. Project: 0 stop (the default), 1 play to end.
        if (bit_fields(params, "byBitVector", 1).integer_or("eOnSwitchMode", 1) == 0) {
            settings.push_back({"OnSwitchChange", PropType::Int16, std::int64_t{1}});
        }
        if (const double fade = params.number_or("FadeInTime", 0); fade != 0) {
            settings.push_back({"FadeInTime", PropType::Real64, fade / 1000.0, true});
        }
        if (const double fade = params.number_or("FadeOutTime", 0); fade != 0) {
            settings.push_back({"FadeOutTime", PropType::Real64, fade / 1000.0, true});
        }
        if (!settings.empty()) {
            XmlElement& list = behavior.add("PropertyList");
            for (const Property& property : settings) {
                list.add(property_xml(property));
            }
        }
    }
    if (behaviors.has_children()) {
        info.add(std::move(behaviors));
    }

    // Wwise writes no assignment for a switch without objects, and refuses
    // to load an empty <ItemList/>.
    std::vector<XmlElement> groupings;
    for (const NodeView& package : initial.list("SwitchList").items()) {
        const auto value = value_ref(package.integer_or("ulSwitchID", 0));
        if (!value) {
            continue;
        }
        XmlElement grouping("Grouping");
        grouping.add(object_ref({value->name, value->id, std::nullopt}, "SwitchRef"));
        XmlElement& items = grouping.add("ItemList");
        for (const std::int64_t node : package.object("NodeList").integers("NodeID")) {
            if (const auto ref = child_ref(id, node)) {
                items.add(object_ref({ref->name, ref->id, std::nullopt}, "ItemRef"));
            }
        }
        if (items.has_children()) {
            groupings.push_back(std::move(grouping));
        }
    }
    if (!groupings.empty()) {
        XmlElement& list = info.add("GroupingList");
        for (XmlElement& grouping : groupings) {
            list.add(std::move(grouping));
        }
    }
}

}  // namespace wwtools::project
