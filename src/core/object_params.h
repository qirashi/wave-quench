#pragma once

#include <wwiser/node.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The settings of an audio object or a bus as the property editor groups
// them: the properties of its AkPropBundle with their randomizer ranges, and
// the fields of the same meaning. The fields are those of the parsed tree, so
// they can be edited in place. Values by state and RTPC are not here
// (core/states.h, core/rtpc.h).

namespace wq {

enum class ParamGroup : std::uint8_t {
    Main,          // volume, pitch, filters, loops
    Conversion,    // make-up gain, codec
    Streaming,     // where the .wem is, prefetch, look-ahead
    Optimization,  // priority, virtual voices, instance limit
    Routing,       // output bus, aux sends, effects
    Positioning,
    Midi,
    Other,
};

// What a field refers to, so it is chosen from a list.
enum class ParamRef : std::uint8_t {
    None,
    Bus,     // any bus: the output bus, the parent of a bus
    AuxBus,  // an aux bus: user sends, reflections
};

struct ObjectParam {
    ParamGroup group = ParamGroup::Other;
    std::string name;                      // the AkPropID ("Volume") or the field ("bKillNewest")
    bool property = false;                 // of an AkPropBundle
    const wwiser::Field* value = nullptr;  // nullptr: not in the bank, `fallback` applies
    const wwiser::Field* min = nullptr;    // the randomizer range of a property
    const wwiser::Field* max = nullptr;
    std::optional<double> fallback;  // Wwise's default of a property the bank leaves out
    ParamRef ref = ParamRef::None;
    int nth = 0;  // of a field the bank repeats (auxID 1-4); 0 if it is one
};

// Audio objects (NodeBaseParams) and buses; not events, actions, states...
bool has_object_params(const wwiser::Object& object);

// By group, in the order of ParamGroup; properties the bank leaves out only
// when Wwise shows them for this kind of object (volume, pitch...).
std::vector<ObjectParam> object_params(const wwiser::Object& object);

}  // namespace wq
