#include "core/states.h"

#include "core/rtpc.h"

#include <wwiser/hierarchy.h>

namespace wq {
namespace {

// The pProps of every prop bundle directly below `owner`:
// "AkPropBundle<float,unsigned short>" of an AkState (v146+) or of
// a CAkState's "StateInitialValues".
std::vector<StateValue> bundle_values(const NodeView& owner) {
    std::vector<StateValue> values;
    for (const NodeView& bundle : owner.items()) {
        for (const NodeView& prop : bundle.list("pProps").items()) {
            const std::int64_t id = prop.integer_or("pID", 0);
            values.push_back({id, parameter_name(prop, id), prop.number_or("pValue", 0), prop.field("pValue")});
        }
    }
    return values;
}

}  // namespace

StateChunk read_state_chunk(const NodeView& chunk) {
    StateChunk out;
    for (const NodeView& item : chunk.list("stateProps").items()) {
        const std::int64_t id = item.integer_or("PropertyId", 0);
        out.properties.push_back({id, parameter_name(item, id), item.integer_or("accumType", 0),
                                  item.integer_or("inDb", 0) != 0});
    }
    for (const NodeView& item : chunk.list("pStateChunks").items()) {
        StateGroupUse group{item.integer_or("ulStateGroupID", 0), item.integer_or("eStateSyncType", 0), {}};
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
