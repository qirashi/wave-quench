#pragma once

#include "core/property_table.h"

#include <wwiser/node.h>

#include <optional>
#include <string>
#include <vector>

// The settings of an audio object or a bus as the property editor groups
// them: the properties of its AkPropBundle with their randomizer ranges, and
// the fields of the same meaning, described by core/property_table.h. The
// fields are those of the parsed tree, so they can be edited in place.
// Values by state and RTPC are not here (core/states.h, core/rtpc.h).

namespace wq {

struct ObjectParam {
    ParamGroup group = ParamGroup::Other;
    std::string name;                      // the AkPropID ("Volume") or the field ("bKillNewest")
    bool property = false;                 // of an AkPropBundle
    const wwiser::Field* value = nullptr;  // nullptr: not in the bank, `fallback` applies
    const wwiser::Field* min = nullptr;    // the randomizer range of a property
    const wwiser::Field* max = nullptr;
    std::optional<double> fallback;      // Wwise's default of a property the bank leaves out
    const PropertyInfo* info = nullptr;  // nullptr: not in the table
    int nth = 0;                         // of a field the bank repeats (auxID 1-4); 0 if it is one
};

// Audio objects (NodeBaseParams) and buses; not events, actions, states...
bool has_object_params(const wwiser::Object& object);

// By group, in the order of ParamGroup; properties the bank leaves out only
// when Wwise shows them for this kind of object (volume, pitch...).
std::vector<ObjectParam> object_params(const wwiser::Object& object);

}  // namespace wq
