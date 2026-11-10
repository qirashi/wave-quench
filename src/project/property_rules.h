#pragma once

#include "project/project_object.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// How a value of a bank AkPropBundle becomes a property of a project object.
// One table describes every simple property; values that need logic (loop
// count, attenuation reference, action times) are handled by the export.

namespace wq::project {

// Kind of object a default belongs to: some defaults differ for busses.
enum class PropOwner : unsigned char { Audio, Bus };

struct PropertyRule {
    std::string_view bank;     // AkPropID name in the library tables
    std::string_view project;  // property name in .wwu
    PropType type;
    bool linked;               // written as <ValueList> (per platform)
    double audio_default;      // not written when equal to it
    double bus_default;
};

// Rule for a bank property name, or nullptr.
const PropertyRule* property_rule(std::string_view bank_name);

double rule_default(const PropertyRule& rule, PropOwner owner) noexcept;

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
