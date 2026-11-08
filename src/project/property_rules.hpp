#pragma once

#include "project/wwise_object.hpp"

#include <optional>
#include <string>
#include <string_view>

// How a value of a bank AkPropBundle becomes a property of a Wwise object.
// One table describes every simple property; values that need logic (loop
// count, attenuation reference, action times) are handled by the export.

namespace wwtools::project {

// Kind of object a default belongs to: some defaults differ for busses.
enum class PropOwner : unsigned char { Audio, Bus };

struct PropertyRule {
    std::string_view bank;   // AkPropID name in the library tables
    std::string_view wwise;  // property name in .wwu
    PropType type;
    bool linked;             // written as <ValueList> (per platform)
    double audio_default;    // not written when equal to it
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

}  // namespace wwtools::project
