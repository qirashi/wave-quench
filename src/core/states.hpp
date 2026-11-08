#pragma once

#include "core/bank_view.hpp"

#include <cstdint>
#include <string>
#include <vector>

// Properties of an audio object or a bus by state (StateChunk): which
// properties states may change, and per state group the states that change
// them (each points to a CAkState with the values). Read once from the parsed
// bank for the project export, and later for playback with states.

namespace wwtools {

// A property that states may change (AkStatePropertyInfo).
struct StateProperty {
    std::int64_t param_id = 0;  // AkRTPC_ParameterID
    std::string param;          // its name in the bank's table: "Volume", "LPF"...
    std::int64_t accumulation = 0;  // AkRtpcAccum: 2 additive, 4 boolean...
    bool in_db = false;
};

struct StateAssignment {
    std::int64_t state_id = 0;
    std::int64_t values_id = 0;  // the CAkState with the values (ulStateInstanceID)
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

// A value of a CAkState: the property and its offset for the state.
struct StateValue {
    std::int64_t param_id = 0;
    std::string param;
    double value = 0;
};

// The "StateChunk" object of an audio object or a bus.
StateChunk read_state_chunk(const NodeView& chunk);

// Values of a CAkState object.
std::vector<StateValue> read_state_values(const NodeView& state);

}  // namespace wwtools
