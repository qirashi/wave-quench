#include "core/strings.h"
#include "project/project_builder.h"

#include <wwiser/fnv.h>
#include <wwiser/hierarchy.h>

#include <format>
#include <unordered_set>

// Events with their actions (one work unit per bank) and the SoundBanks.

namespace wq::project {
namespace {

// Kinds of bank actions (high byte of ulActionType).
enum ActionKind : std::int64_t {
    kStop = 0x01, kPause = 0x02, kResume = 0x03, kPlay = 0x04, kMute = 0x06, kUnmute = 0x07,
    kSetPitch = 0x08, kResetPitch = 0x09, kSetVolume = 0x0A, kResetVolume = 0x0B, kSetBusVolume = 0x0C,
    kResetBusVolume = 0x0D, kSetLpf = 0x0E, kResetLpf = 0x0F, kUseState = 0x10, kUnuseState = 0x11,
    kSetState = 0x12, kSetGameParameter = 0x13, kResetGameParameter = 0x14, kSetSwitch = 0x19,
    kBypassFx = 0x1A, kResetBypassFx = 0x1B, kBreak = 0x1C, kTrigger = 0x1D, kSeek = 0x1E, kRelease = 0x1F,
    kSetHpf = 0x20, kPlayEvent = 0x21, kResetPlaylist = 0x22, kResetHpf = 0x30,
};

std::int64_t action_kind(const wwiser::Object& action, std::int64_t type) {
    // Wwise 2023.1 reuses legacy Bypass FX opcodes for Break and Trigger.
    if (action.root().version() >= 150) {
        if (action.name() == "CAkActionBreak") {
            return kBreak;
        }
        if (action.name() == "CAkActionTrigger") {
            return kTrigger;
        }
    }
    return (type >> 8) & 0xFF;
}

// ActionType of the project (WObjects "Action") for a bank kind and scope
// (low byte: 2/3 one object, 4/5 all, 8/9 all except). 0: not supported.
std::int64_t project_action_type(std::int64_t kind, std::int64_t scope) {
    const bool all = scope == 4 || scope == 5 || scope == 8 || scope == 9;
    switch (kind) {
        case kStop: return all ? 3 : 2;
        case kPause: return all ? 8 : 7;
        case kResume: return all ? 10 : 9;
        case kPlay: return 1;
        case kMute: return 4;
        case kUnmute: return all ? 6 : 5;
        case kSetPitch: return 13;
        case kResetPitch: return all ? 19 : 18;
        case kSetVolume: return 12;
        case kResetVolume: return all ? 17 : 16;
        case kSetBusVolume: return 11;
        case kResetBusVolume: return all ? 15 : 14;
        case kSetLpf: return 26;
        case kResetLpf: return all ? 28 : 27;
        case kUseState: return 20;
        case kUnuseState: return 21;
        case kSetState: return 22;
        case kSetGameParameter: return 38;
        case kResetGameParameter: return 39;
        case kSetSwitch: return 23;
        case kBypassFx: return 24;
        case kResetBypassFx: return all ? 33 : 32;
        case kBreak: return 34;
        case kTrigger: return 35;
        case kSeek: return all ? 37 : 36;
        case kRelease: return 40;
        case kSetHpf: return 29;
        case kPlayEvent: return 41;
        case kResetPlaylist: return 42;
        case kResetHpf: return all ? 31 : 30;
        default: return 0;
    }
}

// Actions that act on a game object or globally ("_O" is per game object).
bool has_scope(std::int64_t kind) {
    return kind != kSetState && kind != kSetSwitch && kind != kUseState && kind != kUnuseState &&
           kind != kPlay && kind != kTrigger && kind != kPlayEvent;
}

// Property of a "set" action that holds its value.
struct ValueProperty {
    std::string_view name;
    PropType type;
};

std::optional<ValueProperty> value_property(std::int64_t kind) {
    switch (kind) {
        case kSetVolume:
        case kSetBusVolume: return ValueProperty{"Volume", PropType::Real64};
        case kSetPitch: return ValueProperty{"Pitch", PropType::Int32};
        case kSetLpf: return ValueProperty{"Lowpass", PropType::Int16};
        case kSetHpf: return ValueProperty{"Highpass", PropType::Int16};
        default: return std::nullopt;
    }
}

// Actions whose fade is a fade-out: their curve is FadeOutCurve (WObjects
// "Action" shows FadeInCurve for the others).
bool fades_out(std::int64_t kind) {
    switch (kind) {
        case kStop:
        case kPause:
        case kMute:
        case kResetVolume:
        case kResetBusVolume:
        case kResetPitch:
        case kResetLpf:
        case kResetHpf:
        case kResetGameParameter: return true;
        default: return false;
    }
}

bool resets_value(std::int64_t kind) {
    return kind == kResetVolume || kind == kResetBusVolume || kind == kResetPitch || kind == kResetLpf ||
           kind == kResetHpf;
}

// The effect slots of a bypass action: bit n is slot n, bit 4 all of them.
constexpr std::int64_t kAllEffectsMask = 0x10;
constexpr int kEffectSlots = 4;

std::int64_t fade_curve(const NodeView& initial) {
    for (const std::string_view name : {"PlayActionParams", "ActiveActionParams", "ValueActionParams"}) {
        if (const NodeView params = initial.object(name)) {
            return NodeView(params.field("byBitVector")).integer_or("eFadeCurve", 4);
        }
    }
    return 4;
}

// Bypass FX actions: all effects (BypassEffect, the default) or some slots.
void apply_bypass_slots(std::int64_t mask, ProjectObject& out) {
    if ((mask & kAllEffectsMask) != 0) {
        return;
    }
    out.set("BypassEffect", PropType::Bool, false);
    for (int slot = 0; slot < kEffectSlots; ++slot) {
        if ((mask & (std::int64_t{1} << slot)) != 0) {
            out.set(std::format("BypassEffect{}", slot), PropType::Bool, true);
        }
    }
}

}  // namespace

// ------------------------------------------------------------------ events

void ProjectBuilder::assign_event_identities() {
    NameScope scope;
    for (const wwiser::Object* event : events_) {
        const std::int64_t id = id_of(*event);
        auto name = scope.take(hashed_name(id), id);
        const auto& bank = event->root().bank_name();
        const auto unit = report_work_unit_id(kEvents, bank, id, name);
        events_ids_[id] = {std::move(name), Guid::from_key(std::format("event:{}", id)), unit};
    }
    for (const wwiser::Object* event : dialogue_events_) {
        const std::int64_t id = id_of(*event);
        auto name = scope.take(hashed_name(id), id);
        const auto& bank = event->root().bank_name();
        const auto unit = report_work_unit_id(kDynamicDialogue, bank, id, name);
        dialogue_ids_[id] = {std::move(name), Guid::from_key(std::format("dialogue:{}", id)), unit};
    }
}

std::optional<ObjectRef> ProjectBuilder::dialogue_ref(std::int64_t id) const {
    const auto it = dialogue_ids_.find(id);
    return it == dialogue_ids_.end() ? std::nullopt : std::optional(it->second.ref());
}

std::optional<ObjectRef> ProjectBuilder::event_ref(std::int64_t id) const {
    const auto it = events_ids_.find(id);
    return it == events_ids_.end() ? std::nullopt : std::optional(it->second.ref());
}

void ProjectBuilder::build_events() {
    for (const wwiser::Object* event : events_) {
        const Identity& identity = events_ids_.at(id_of(*event));
        ProjectObject out("Event", identity.name, identity.id);
        for (const wwiser::Object* action : workspace_.hierarchy().actions(*event)) {
            if (auto object = action_object(*action)) {
                out.add_child(std::move(*object));
                ++report_.actions;
            }
        }
        ++report_.events;
        auto& unit = report_work_unit(kEvents, event->root().bank_name(), id_of(*event), identity.name);
        add_report_object(unit, id_of(*event), std::move(out));
    }
}

void ProjectBuilder::build_dialogue_events() {
    for (const wwiser::Object* event : dialogue_events_) {
        const Identity& identity = dialogue_ids_.at(id_of(*event));
        ProjectObject out("DialogueEvent", identity.name, identity.id);
        const NodeView initial = initial_values(*event);
        if (const std::int64_t probability = initial.integer_or("uProbability", 100); probability != 100) {
            out.set("Probability", PropType::Int32, probability);
        }
        const DecisionTree tree = read_decision_tree(initial);
        if (tree.mode != 0) {
            out.set("Mode", PropType::Int16, tree.mode);
        }
        if (!tree.arguments.empty()) {
            const auto audio = [this](std::int64_t node) { return audio_ref(node); };
            apply_decision_tree(tree, audio, Text::ExportOwnerDialogueEvent, out);
        } else if (tree.root.audio_node_id != 0) {
            note(Text::ExportDialogueEventRootObject);
        }
        if (initial.object("AkPropBundle<AkPropValue,unsigned char>").integer_or("cProps", 0) != 0) {
            note(Text::ExportDialogueEventProperties);
        }
        ++report_.dialogue_events;
        auto& unit = report_work_unit(kDynamicDialogue, event->root().bank_name(), id_of(*event), identity.name);
        add_report_object(unit, id_of(*event), std::move(out));
    }
}

std::optional<ProjectObject> ProjectBuilder::action_object(const wwiser::Object& action) {
    const std::int64_t id = id_of(action);
    const std::int64_t type = NodeView(&action).integer_or("ulActionType", 0);
    const std::int64_t kind = action_kind(action, type);
    const std::int64_t scope = type & 0xFF;
    const std::int64_t project_type = project_action_type(kind, scope);
    if (project_type == 0) {
        note(Text::ExportActionsNotCarried, action.name());
        return std::nullopt;
    }

    const NodeView initial = initial_values(action);
    ProjectObject out("Action", "", Guid::from_key(std::format("action:{}", id)), static_cast<std::uint32_t>(id));
    const bool unbypass =
        kind == kBypassFx && initial.object("BypassFXActionParams").integer_or("bIsBypass", 1) == 0;
    if (unbypass) {
        out.set("ActionType", PropType::Int16, std::int64_t{25});  // UnBypassFX
    } else if (project_type != 1) {
        out.set("ActionType", PropType::Int16, project_type);
    }
    if (has_scope(kind) && (scope == 2 || scope == 4 || scope == 8)) {
        out.set("Scope", PropType::Int16, std::int64_t{1});  // global, not per game object
    }

    apply_action_target(action, kind, out);
    apply_action_params(initial, kind, out);
    apply_action_exceptions(initial, id, out);
    return out;
}

// Objects an "all except" action leaves alone: one EventActionException child
// per object (ExceptParams of the bank), referencing it as its Target.
void ProjectBuilder::apply_action_exceptions(const NodeView& initial, std::int64_t action_id, ProjectObject& out) {
    for (const std::string_view name : {"ActiveActionParams", "ValueActionParams", "BypassFXActionParams"}) {
        const NodeView list = initial.object(name).object("ExceptParams").list("listElementException");
        for (const NodeView& item : list.items()) {
            const std::int64_t id = item.integer_or("ulID", 0);
            const bool is_bus = item.integer_or("bIsBus", 0) != 0;
            const std::optional<ObjectRef> ref = is_bus ? bus_ref(id) : audio_ref(id);
            if (!ref) {
                note(Text::ExportActionExceptionNotFound);
                continue;
            }
            ProjectObject exception("EventActionException", "",
                                  Guid::from_key(std::format("action-exception:{}:{}", action_id, id)));
            exception.reference("Target", *ref);
            out.add_child(std::move(exception));
        }
    }
}

void ProjectBuilder::apply_action_target(const wwiser::Object& action, std::int64_t kind, ProjectObject& out) {
    const NodeView initial = initial_values(action);
    const std::int64_t target = initial.integer_or("idExt", 0);
    const bool is_bus = NodeView(initial.field("idExt_4")).integer_or("bIsBus", 0) != 0;
    std::optional<ObjectRef> ref;
    if (kind == kSetState) {
        const NodeView params = initial.object("StateActionParams");
        ref = state_ref(params.integer_or("ulStateGroupID", 0), params.integer_or("ulTargetStateID", 0));
    } else if (kind == kSetSwitch) {
        const NodeView params = initial.object("SwitchActionParams");
        ref = switch_ref(params.integer_or("ulSwitchGroupID", 0), params.integer_or("ulSwitchStateID", 0));
    } else if (kind == kSetGameParameter || kind == kResetGameParameter) {
        ref = game_param_ref(target);
    } else if (kind == kPlayEvent) {
        ref = event_ref(target);
    } else if (kind == kTrigger) {
        ref = trigger_ref(target);
    } else if (target != 0) {
        ref = is_bus ? bus_ref(target) : audio_ref(target);
        if (!ref && !is_bus) {
            ref = bus_ref(target);
        }
    }
    if (ref) {
        out.reference("Target", *ref);
    } else if (target != 0 || kind == kSetState || kind == kSetSwitch) {
        note(Text::ExportActionTargetNotFound);
    }
}

void ProjectBuilder::apply_action_params(const NodeView& initial, std::int64_t kind, ProjectObject& out) {
    for (const BankProp& prop : bank_props(initial)) {
        if (prop.name == "DelayTime") {  // ms, an int
            out.set("Delay", PropType::Real64, union_int(prop.bits) / 1000.0);
        } else if (prop.name == "TransitionTime") {
            out.set("FadeTime", PropType::Real64, union_int(prop.bits) / 1000.0);
        } else if (prop.name == "Probability") {
            if (prop.value != 100) {
                out.set("Probability", PropType::Real64, prop.value);
            }
        } else {
            note(Text::ExportActionPropertyNotCarried, prop.name);
        }
    }
    apply_action_ranges(initial, out);
    if (const std::int64_t curve = fade_curve(initial); curve != 4) {
        out.set(fades_out(kind) ? "FadeOutCurve" : "FadeInCurve", PropType::Int16, curve);
    }

    if (kind == kPause) {
        const NodeView bits(initial.object("ActiveActionParams").object("PauseActionSpecificParams").field("byBitVector"));
        if (bits.integer_or("bIncludePendingResume", 1) == 0) {
            out.set("PauseDelayedResumeAction", PropType::Bool, false);
        }
    } else if (kind == kResume) {
        const NodeView bits(
            initial.object("ActiveActionParams").object("ResumeActionSpecificParams").field("byBitVector"));
        if (bits.integer_or("bIsMasterResume", 0) != 0) {
            out.set("MasterResume", PropType::Bool, true);
        }
    } else if (resets_value(kind)) {
        // The authoring tool keeps "relative" on a reset too (eValueMeaning Offset).
        const NodeView params = initial.object("ValueActionParams").object("AkPropActionSpecificParams");
        if (params.integer_or("eValueMeaning", 1) == 2) {
            out.set("AbsoluteOrRelative", PropType::Int16, std::int64_t{1});
        }
    } else if (const auto value = value_property(kind)) {
        const NodeView params = initial.object("ValueActionParams").object("AkPropActionSpecificParams");
        const double base = params.object("RandomizerModifier").number_or("base", 0);
        if (value->type == PropType::Real64) {
            out.set(std::string(value->name), value->type, base);
        } else {
            out.set(std::string(value->name), value->type, static_cast<std::int64_t>(std::llround(base)));
        }
        if (params.integer_or("eValueMeaning", 1) == 2) {
            out.set("AbsoluteOrRelative", PropType::Int16, std::int64_t{1});
        }
    } else if (kind == kSetGameParameter || kind == kResetGameParameter) {
        const NodeView params = initial.object("ValueActionParams").object("GameParameterActionSpecificParams");
        if (kind == kSetGameParameter) {
            out.set("GameParameterValue", PropType::Real64,
                    params.object("RANGED_PARAMETER<float>").number_or("base", 0));
            if (params.integer_or("eValueMeaning", 1) == 2) {
                out.set("AbsoluteOrRelative", PropType::Int16, std::int64_t{1});
            }
        }
        if (params.integer_or("bBypassTransition", 0) != 0) {
            out.set("BypassGameParameterInternalTransition", PropType::Bool, true);
        }
    } else if (kind == kBypassFx || kind == kResetBypassFx) {
        apply_bypass_slots(initial.object("BypassFXActionParams").integer_or("uTargetMask", kAllEffectsMask), out);
    } else if (kind == kSeek) {
        const NodeView params = initial.object("SeekActionParams");
        const NodeView seek = params.object("RandomizerModifier");
        const bool percent = params.integer_or("bIsSeekRelativeToDuration", 0) != 0;
        const double scale = percent ? 100.0 : 1.0 / 1000.0;  // a fraction / ms in the bank
        const std::string name = percent ? "SeekPercent" : "SeekTime";
        if (!percent) {
            out.set("SeekType", PropType::Int16, std::int64_t{1});
        }
        out.set(name, PropType::Real64, seek.number_or("fSeekValue", 0) * scale);
        const double min = seek.number_or("fSeekValueMin", 0);
        const double max = seek.number_or("fSeekValueMax", 0);
        if (min != 0 || max != 0) {
            const Guid modifier = Guid::from_key(std::format("modifier:{}:{}", out.id().text(), name));
            out.set_modifier(name, PropType::Real64, PropValue(seek.number_or("fSeekValue", 0) * scale), false,
                             {modifier, min * scale, max * scale});
        }
        if (params.integer_or("bSnapToNearestMarker", 0) != 0) {
            out.set("SeekToMarker", PropType::Bool, true);
        }
    }
}

// Randomizers of the delay and the fade time (ms ints in the bank, the
// project in seconds; the value itself stays, only the range is added).
void ProjectBuilder::apply_action_ranges(const NodeView& initial, ProjectObject& out) {
    for (const BankRange& range : bank_ranges(initial)) {
        const std::string_view name = range.name == "DelayTime"        ? "Delay"
                                      : range.name == "TransitionTime" ? "FadeTime"
                                                                       : "";
        if (name.empty()) {
            note(Text::ExportRandomizerNotCarried, range.name);
            continue;
        }
        const Modifier modifier{Guid::from_key(std::format("modifier:{}:{}", out.id().text(), name)),
                                union_int(range.min_bits) / 1000.0, union_int(range.max_bits) / 1000.0};
        out.set_modifier(std::string(name), PropType::Real64, PropValue(0.0), false, modifier);
    }
}

// ------------------------------------------------------------------ soundbanks

void ProjectBuilder::build_soundbanks() {
    std::unordered_set<std::string> done;
    WorkUnit& unit = work_unit(kSoundBanks, std::string(kDefaultWorkUnit));
    for (const wwiser::Root* bank : workspace_.roots()) {
        const std::string name = bank->bank_name();
        const std::string key = lowercase(name);
        if (key == "init" || !done.insert(key).second) {
            continue;  // Init is made by the authoring tool; language versions share one SoundBank
        }
        if (bank->id() && wwiser::fnv::hash(name) != static_cast<std::uint32_t>(*bank->id())) {
            note(Text::ExportBankNameIdMismatch);
        }

        std::vector<std::int64_t> events;
        const std::vector<std::int64_t> structures = bank_inclusions(*bank, events);
        ProjectObject out("SoundBank", name, Guid::from_key("soundbank:" + key));
        XmlElement& inclusions = out.section("ObjectInclusionList");
        auto include = [&](const std::optional<ObjectRef>& ref, std::string_view filter) {
            if (ref) {
                inclusions.add(object_ref(*ref)).attr("Origin", "Manual").attr("Filter", std::string(filter));
            }
        };
        for (const std::int64_t event : events) {
            const std::optional<ObjectRef> ref = event_ref(event);
            include(ref ? ref : dialogue_ref(event), "7");  // events, structures, media
        }
        for (const std::int64_t structure : structures) {
            include(audio_ref(structure), "6");  // structures, media
        }
        // Init contains the bus effect, while its impulse must be included in a regular SoundBank.
        if (const auto it = convolution_bus_inclusions_.find(key); it != convolution_bus_inclusions_.end()) {
            for (const auto& bus : it->second) {
                include(bus, "4");  // media only
            }
        }
        out.section("ObjectExclusionList");
        out.section("GameSyncExclusionList");
        unit.objects.push_back(std::move(out));
        ++report_.soundbanks;
    }
}

std::vector<std::int64_t> ProjectBuilder::bank_inclusions(const wwiser::Root& bank,
                                                          std::vector<std::int64_t>& events) const {
    // Objects the bank's events reach: their targets and everything below.
    std::unordered_set<std::int64_t> reached;
    std::vector<std::int64_t> stack;
    std::vector<std::int64_t> in_bank;
    for (const wwiser::Object* item : wwiser::hirc_items(bank)) {
        const std::int64_t id = id_of(*item);
        if (item->name() == "CAkEvent") {
            if (events_ids_.contains(id)) {
                events.push_back(id);
            }
            for (const wwiser::Object* action : workspace_.hierarchy().actions(*item)) {
                if (const wwiser::Object* target = workspace_.hierarchy().target(*action)) {
                    stack.push_back(id_of(*target));
                }
            }
        } else if (item->name() == "CAkDialogueEvent") {
            if (dialogue_ids_.contains(id)) {
                events.push_back(id);
            }
            for (const DecisionPath& path : decision_paths(read_decision_tree(initial_values(*item)))) {
                stack.push_back(path.audio_node_id);
            }
        } else if (audio_.contains(id)) {
            in_bank.push_back(id);
        }
    }
    while (!stack.empty()) {
        const std::int64_t id = stack.back();
        stack.pop_back();
        if (!reached.insert(id).second) {
            continue;
        }
        if (const auto it = children_.find(id); it != children_.end()) {
            stack.insert(stack.end(), it->second.begin(), it->second.end());
        }
    }

    // Objects no event reaches are included themselves: the topmost ones.
    const std::unordered_set<std::int64_t> unreached = [&] {
        std::unordered_set<std::int64_t> ids;
        for (const std::int64_t id : in_bank) {
            if (!reached.contains(id)) {
                ids.insert(id);
            }
        }
        return ids;
    }();
    std::vector<std::int64_t> structures;
    for (const std::int64_t id : in_bank) {
        const auto parent = parent_.find(id);
        if (unreached.contains(id) && (parent == parent_.end() || !unreached.contains(parent->second))) {
            structures.push_back(id);
        }
    }
    return structures;
}

}  // namespace wq::project
