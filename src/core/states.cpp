#include "core/states.h"

#include "core/rtpc.h"

#include <wwiser/hierarchy.h>

#include <iterator>

namespace wq {
namespace {

std::string state_parameter_name(const NodeView& node, std::int64_t id) {
    // v146+ encodes the effect slot in the high byte of the BypassFX property.
    constexpr std::string_view bypass[] = {"BypassFX0", "BypassFX1", "BypassFX2", "BypassFX3"};
    const auto slot = id >> 8;
    if (node.node()->root().version() >= 146 && (id & 0xFF) == 0x30 && slot >= 0 && slot < std::ssize(bypass)) {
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
    return bundle_values(state.object("StateInitialValues"));
}

std::optional<std::vector<StateValue>> state_values(const StateAssignment& state,
                                                    const wwiser::Hierarchy& hierarchy) {
    if (state.values_id == 0) {
        return state.values;
    }
    const wwiser::Object* object = hierarchy.object(state.values_id);
    if (!object) {
        return std::nullopt;
    }
    return read_state_values(NodeView(object));
}

}  // namespace wq
