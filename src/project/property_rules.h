#pragma once

#include "project/project_object.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// How a value of a bank AkPropBundle becomes a property of a project object.
// The table of core/property_table.h describes every simple property; values
// that need logic (loop count, attenuation reference, action times) are
// handled by the export.

namespace wq::project {

// The entry of a bank property written as a project property, or nullptr.
const PropertyInfo* exported_property(std::string_view bank_name);

// The property an AkRTPC_ParameterID drives (RTPCs, states). The names are
// AkPropID names, plus entries only the parameter table has.
struct ParameterProperty {
    std::string name;
    PropType type;
    bool linked;
    bool filter;  // LPF/HPF: its RTPC curve has the filter flag
};

std::optional<ParameterProperty> parameter_property(std::string_view param);

// parameter_property() as a PropertyResolver of audio objects and busses.
inline std::optional<ParameterProperty> object_parameter(std::int64_t, std::string_view param) {
    return parameter_property(param);
}

// RTPC parameters of the 2D position, on the Panner object of an audio
// object (PanX, PanY); nullopt for the others.
std::optional<ParameterProperty> panner_parameter(std::int64_t id, std::string_view param);

// A bank value (always a number) as a value of that property type.
PropValue typed_value(PropType type, double value);

// The property of a modulator for an AkModulatorPropID name ("Lfo_Depth"...).
struct ModulatorProperty {
    std::string name;
    PropType type;
    double default_value;  // the project's; a randomizer of a missing property is set on it
};

std::optional<ModulatorProperty> modulator_property(std::string_view bank_name);

}  // namespace wq::project
