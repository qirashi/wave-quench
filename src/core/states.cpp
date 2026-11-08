#include "core/states.hpp"

#include "core/rtpc.hpp"

namespace wwtools {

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
            group.states.push_back({state.integer_or("ulStateID", 0), state.integer_or("ulStateInstanceID", 0)});
        }
        out.groups.push_back(std::move(group));
    }
    return out;
}

std::vector<StateValue> read_state_values(const NodeView& state) {
    std::vector<StateValue> values;
    // StateInitialValues / AkPropBundle<float,unsigned short> / pProps
    for (const NodeView& bundle : state.object("StateInitialValues").items()) {
        for (const NodeView& prop : bundle.list("pProps").items()) {
            const std::int64_t id = prop.integer_or("pID", 0);
            values.push_back({id, parameter_name(prop, id), prop.number_or("pValue", 0)});
        }
    }
    return values;
}

}  // namespace wwtools
