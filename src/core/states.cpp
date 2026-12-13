#include "core/states.h"

#include "core/rtpc.h"

#include <wwiser/hierarchy.h>
#include <wwiser/defs.h>
#include <wwiser/format.h>

#include <iterator>

namespace wq {
namespace {

std::string state_parameter_name(const NodeView& node, std::int64_t id) {
    // v146+ encodes the effect slot in the high byte of the BypassFX property.
    constexpr std::string_view bypass[] = {"BypassFX0", "BypassFX1", "BypassFX2", "BypassFX3"};
    const auto slot = id >> 8;
    const auto& root = node.node()->root();
    if (root.version() >= 146 && root.defs().prop_id().find(id & 0xFF) == "BypassFX" &&
        slot >= 0 && slot < std::ssize(bypass)) {
        return std::string(bypass[slot]);
    }
    return parameter_name(node, id);
}

// The pProps of every prop bundle directly below `owner`:
// "AkPropBundle<float,unsigned short>" of an AkState (v146+) or of
// a CAkState's "StateInitialValues".
std::vector<StateValue> bundle_values(const NodeView& owner) {
    std::vector<StateValue> values;
    for (const NodeView& bundle : owner.items()) {
        for (const NodeView& prop : bundle.list("pProps").items()) {
            const std::int64_t id = prop.integer_or("pID", 0);
            values.push_back({id, state_parameter_name(prop, id), prop.number_or("pValue", 0), prop.field("pValue")});
        }
    }
    return values;
}

constexpr Choice kSyncPoints[] = {
    {0, "Immediate", i18n::Text::ChoiceSyncImmediate}, {1, "Next Grid", i18n::Text::ChoiceSyncNextGrid},
    {2, "Next Bar", i18n::Text::ChoiceSyncNextBar},    {3, "Next Beat", i18n::Text::ChoiceSyncNextBeat},
    {4, "Next Cue", i18n::Text::ChoiceSyncNextCue},    {5, "Next Custom Cue", i18n::Text::ChoiceSyncNextCustomCue},
    {6, "Entry Cue", i18n::Text::ChoiceSyncEntryCue},  {7, "Exit Cue", i18n::Text::ChoiceSyncExitCue},
};

}  // namespace

const ValueSpec& state_sync_spec() {
    static const ValueSpec spec{Editor::Choice, std::nullopt, kSyncPoints};
    return spec;
}

double StateTransitions::seconds(std::int64_t from, std::int64_t to) const {
    const auto matches = [](std::int64_t want, std::int64_t have) { return want == 0 || want == have; };
    for (const Pair& pair : pairs) {
        if (pair.from == from && pair.to == to) {
            return pair.seconds;
        }
    }
    for (const Pair& pair : pairs) {
        if (matches(pair.from, from) && matches(pair.to, to)) {
            return pair.seconds;
        }
    }
    return default_seconds;
}

std::vector<std::pair<std::int64_t, StateTransitions>> read_state_transitions(const NodeView& global_settings) {
    std::vector<std::pair<std::int64_t, StateTransitions>> groups;
    for (const NodeView& group : global_settings.list("StateGroups").items()) {
        StateTransitions times;
        times.default_seconds = static_cast<double>(group.integer_or("DefaultTransitionTime", 0)) / 1000.0;
        for (const NodeView& pair : group.list("mapTransitions").items()) {
            if (pair.field("StateFrom")) {  // v52 and older also keep custom states in this list
                times.pairs.push_back({pair.integer_or("StateFrom", 0), pair.integer_or("StateTo", 0),
                                       static_cast<double>(pair.integer_or("TransitionTime", 0)) / 1000.0});
            }
        }
        groups.emplace_back(group.integer_or("ulStateGroupID", 0), std::move(times));
    }
    return groups;
}

StateChunk read_state_chunk(const NodeView& chunk) {
    StateChunk out;
    if (chunk.field("ulNumStates")) {
        const NodeView owner(chunk.node()->parent());
        NodeView params = owner.object("NodeInitialParams");
        if (!params) {
            params = owner.object("BusInitialParams");
        }
        const auto group_id = params.integer_or("ulStateGroupID", owner.integer_or("ulStateGroupID", 0));
        if (group_id != 0) {
            const auto* sync = chunk.field("eStateSyncType");
            if (!sync) {
                sync = chunk.field("eStateSyncType?");
            }
            if (!sync) {
                sync = owner.field("eStateSyncType");
            }
            StateGroupUse group{group_id, sync ? sync->int_value() : 0, sync, {}};
            for (const NodeView& state : chunk.list("pStates").items()) {
                // Pre-v53 independent states need the object's ordinary value
                // (NodeInitialParams or BusInitialParams) as their base.
                group.states.push_back({state.integer_or("ulStateID", 0), state.integer_or("ulStateInstanceID", 0),
                                        {}, params ? params : owner});
            }
            out.groups.push_back(std::move(group));
        }
        return out;
    }
    for (const NodeView& item : chunk.list("stateProps").items()) {
        const std::int64_t id = item.integer_or("PropertyId", 0);
        out.properties.push_back(
            {id, state_parameter_name(item, id), item.integer_or("accumType", 0), item.integer_or("inDb", 0) != 0});
    }
    for (const NodeView& item : chunk.list("pStateChunks").items()) {
        StateGroupUse group{item.integer_or("ulStateGroupID", 0),
                            item.integer_or("eStateSyncType", 0),
                            item.field("eStateSyncType"),
                            {}};
        for (const NodeView& state : item.list("pStates").items()) {
            group.states.push_back(
                {state.integer_or("ulStateID", 0), state.integer_or("ulStateInstanceID", 0), bundle_values(state)});
        }
        out.groups.push_back(std::move(group));
    }
    return out;
}

std::vector<StateValue> read_state_values(const NodeView& state) {
    const auto initial = state.object("StateInitialValues");
    if (const auto legacy = initial.object("AkStdParameters"); legacy) {
        std::vector<StateValue> values;
        constexpr std::string_view names[] = {"Volume", "LFEVolume", "Pitch", "LPF"};
        constexpr std::string_view params[] = {"Volume", "LFE", "Pitch", "LPF"};
        constexpr std::string_view meanings[] = {"eVolumeValueMeaning", "eLFEValueMeaning",
                                                 "ePitchValueMeaning", "eLPFValueMeaning"};
        for (std::size_t i = 0; i < std::size(names); ++i) {
            const auto meaning = state.node()->root().version() <= 52 ? legacy.integer_or(meanings[i], 0) : 2;
            if (meaning != 1 && meaning != 2) {
                continue;  // Default uses the object's normal property.
            }
            if (const auto* field = legacy.field(names[i])) {
                values.push_back({static_cast<std::int64_t>(i), std::string(params[i]), legacy.number_or(names[i], 0),
                                  field, meaning == 1});
            }
        }
        return values;
    }
    return bundle_values(initial);
}

std::optional<std::vector<StateValue>> state_values(const StateAssignment& state,
                                                    const wwiser::Hierarchy& hierarchy) {
    if (state.values_id == 0) {
        return state.values;
    }
    // Prefer the state definition in the owner's bank when IDs are duplicated.
    // Otherwise Hierarchy::object finds it in any loaded bank.
    const wwiser::Object* object = hierarchy.object(state.values_id);
    if (state.legacy_params) {
        if (const auto* near = state.legacy_params.node()->parent()) {
            if (near->kind() == wwiser::NodeKind::Object) {
                object = hierarchy.object(state.values_id, *static_cast<const wwiser::Object*>(near));
            }
        }
    }
    if (!object || object->name() != "CAkState") {
        return std::nullopt;
    }
    auto values = read_state_values(NodeView(object));
    for (StateValue& value : values) {
        if (value.independent) {
            const std::string name = value.param == "LFE" ? "LFEVolume" : value.param;
            value.base_value = state.legacy_params.number_or(
                value.param, state.legacy_params.number_or(name + "Main", 0));
        }
    }
    return values;
}

}  // namespace wq
