#pragma once

#include "core/bank_view.h"
#include "core/value_spec.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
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
    bool independent = false;              // AkValueMeaning in v52 and older
    double base_value = 0;

    double offset() const { return independent ? value - base_value : value; }
};

struct StateAssignment {
    std::int64_t state_id = 0;
    std::int64_t values_id = 0;      // up to v145: the CAkState with the values (ulStateInstanceID)
    std::vector<StateValue> values;  // since v146: the values kept in the state itself
    NodeView legacy_params{};
};

struct StateGroupUse {
    std::int64_t group_id = 0;
    std::int64_t sync_type = 0;                 // music: when a change applies (AkSyncType); 0 immediately
    const wwiser::Field* sync_field = nullptr;  // eStateSyncType, edited in place
    std::vector<StateAssignment> states;
};

struct StateChunk {
    std::vector<StateProperty> properties;
    std::vector<StateGroupUse> groups;
};

// How long a state group takes to go from one state to another (AkStateGroup
// of the global settings, Init.bnk): the time of the pair, else the default.
// A state of 0 in a pair stands for any.
struct StateTransitions {
    struct Pair {
        std::int64_t from = 0;
        std::int64_t to = 0;
        double seconds = 0;
    };
    double default_seconds = 0;
    std::vector<Pair> pairs;

    double seconds(std::int64_t from, std::int64_t to) const;
};

// The state groups of a "GlobalSettingsChunk", by group id.
std::vector<std::pair<std::int64_t, StateTransitions>> read_state_transitions(const NodeView& global_settings);

// How eStateSyncType is chosen: the sync points of music, as the authoring tool names them.
const ValueSpec& state_sync_spec();

// The "StateChunk" object of an audio object or a bus.
StateChunk read_state_chunk(const NodeView& chunk);

// Values of a CAkState object.
std::vector<StateValue> read_state_values(const NodeView& state);

// Values of a state: its own, or those of its CAkState; nullopt if that
// CAkState isn't loaded.
std::optional<std::vector<StateValue>> state_values(const StateAssignment& state,
                                                    const wwiser::Hierarchy& hierarchy);

}  // namespace wq
