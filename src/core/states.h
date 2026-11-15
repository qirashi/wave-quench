#pragma once

#include "core/bank_view.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace wwiser {
class Hierarchy;
}

// Properties of an audio object or a bus by state (StateChunk): which
// properties states may change, and per state group the states that change
// them with their values (up to v145 in a separate CAkState, since v146 in the
// state itself). Read once from the parsed bank for the project export and
// for playback with states.

namespace wq {

// A property that states may change (AkStatePropertyInfo).
struct StateProperty {
    std::int64_t param_id = 0;  // AkRTPC_ParameterID, AkPropID since v146
    std::string param;          // its name in the bank's table: "Volume", "LPF"...
    std::int64_t accumulation = 0;  // AkRtpcAccum: 2 additive, 4 boolean...
    bool in_db = false;
};

// A value of a state: the property and its offset for the state.
struct StateValue {
    std::int64_t param_id = 0;
    std::string param;
    double value = 0;
    const wwiser::Field* field = nullptr;  // pValue, edited in place
};

struct StateAssignment {
    std::int64_t state_id = 0;
    std::int64_t values_id = 0;      // up to v145: the CAkState with the values (ulStateInstanceID)
    std::vector<StateValue> values;  // since v146: the values kept in the state itself
};

struct StateGroupUse {
    std::int64_t group_id = 0;
    std::int64_t sync_type = 0;  // music: when a change applies; 0 immediately
    std::vector<StateAssignment> states;
};

struct StateChunk {
    std::vector<StateProperty> properties;
    std::vector<StateGroupUse> groups;
};

// The "StateChunk" object of an audio object or a bus.
StateChunk read_state_chunk(const NodeView& chunk);

// Values of a CAkState object.
std::vector<StateValue> read_state_values(const NodeView& state);

// Values of a state: its own, or those of its CAkState; nullopt if that
// CAkState isn't loaded.
std::optional<std::vector<StateValue>> state_values(const StateAssignment& state,
                                                    const wwiser::Hierarchy& hierarchy);

}  // namespace wq
