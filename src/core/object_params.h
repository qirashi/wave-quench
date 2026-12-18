#pragma once

#include "core/plugin_layouts.h"
#include "core/property_table.h"

#include <wwiser/node.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The settings of an audio object, a bus or a modulator as the property
// editor groups them: the properties of its AkPropBundle with their randomizer ranges, and
// the fields of the same meaning, described by core/property_table.h. The
// fields are those of the parsed tree, so they can be edited in place.
// Values by state and RTPC are not here (core/states.h, core/rtpc.h).

namespace wq {

struct ObjectParam {
    ParamGroup group = ParamGroup::Other;
    std::string name;                      // the AkPropID ("Volume") or the field ("bKillNewest")
    bool property = false;                 // of an AkPropBundle
    wwiser::FieldRef value;                // a field or a bit of one; empty: not in the bank, `fallback` applies
    const wwiser::Field* min = nullptr;    // the randomizer range of a property
    const wwiser::Field* max = nullptr;
    std::optional<double> fallback{};      // Wwise's default of a property the bank leaves out
    const PropertyInfo* info = nullptr;  // nullptr: not in the table
    int nth = 0;                         // of a field the bank repeats (auxID 1-4); 0 if it is one
};

// Audio objects (NodeBaseParams), buses and modulators; not events, actions, states...
bool has_object_params(const wwiser::Object& object);

// The properties of a modulator are AkModulatorPropIDs, of the others AkPropIDs.
bool has_modulator_params(const wwiser::Object& object);

// The AkPropBundle of single values of the object's settings, where a
// property the bank leaves out is added; nullptr for objects without
// settings and in banks up to v56, which keep the properties as fields.
const wwiser::Object* value_bundle(const wwiser::Object& object);
// The AkPropBundle of the randomizer ranges, the same way.
const wwiser::Object* range_bundle(const wwiser::Object& object);

// By group, in the order of ParamGroup; properties the bank leaves out only
// when Wwise shows them for this kind of object (volume, pitch...). `only`:
// the setting of that name alone, as the table names it.
std::vector<ObjectParam> object_params(const wwiser::Object& object, std::string_view only = {});

// How a value a state or an RTPC gives to a property is edited: as the
// property, in its range (the authoring tool keeps state offsets and RTPC
// values there too), a flag for a boolean. `param`, `param_id`: as the
// StateChunk and InitialRTPC name the property. `plugin`: of an effect
// object, whose properties are the plugin's parameters by their
// AudioEnginePropertyID. nullptr if the tables don't have the property.
const ValueSpec* sync_value_spec(std::string_view param, std::int64_t param_id, const PluginLayout* plugin);

}  // namespace wq
