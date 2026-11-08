#include "project/property_rules.hpp"

#include <array>

namespace wwtools::project {
namespace {

using enum PropType;

// Names and types checked against .wwu files saved by Wwise 2019.2;
// defaults from its object definitions.
constexpr std::array kRules = {
    PropertyRule{"Volume", "Volume", Real64, true, 0, 0},
    PropertyRule{"Pitch", "Pitch", Int32, true, 0, 0},
    PropertyRule{"LPF", "Lowpass", Int16, true, 0, 0},
    PropertyRule{"HPF", "Highpass", Int16, true, 0, 0},
    PropertyRule{"BusVolume", "BusVolume", Real64, true, 0, 0},
    PropertyRule{"MakeUpGain", "MakeUpGain", Real64, true, 0, 0},
    PropertyRule{"Priority", "Priority", Int16, true, 50, 50},
    PropertyRule{"PriorityDistanceOffset", "PriorityDistanceOffset", Int16, true, -10, -10},
    PropertyRule{"CenterPCT", "CenterPercentage", Int32, true, 0, 100},
    PropertyRule{"PositioningTypeBlend", "SpeakerPanning3DSpatializationMix", Int32, false, 100, 100},
    PropertyRule{"InitialDelay", "InitialDelay", Real64, true, 0, 0},
    PropertyRule{"UserAuxSendVolume0", "UserAuxSendVolume0", Real64, true, 0, 0},
    PropertyRule{"UserAuxSendVolume1", "UserAuxSendVolume1", Real64, true, 0, 0},
    PropertyRule{"UserAuxSendVolume2", "UserAuxSendVolume2", Real64, true, 0, 0},
    PropertyRule{"UserAuxSendVolume3", "UserAuxSendVolume3", Real64, true, 0, 0},
    PropertyRule{"UserAuxSendLPF0", "UserAuxSendLPF0", Int16, true, 0, 0},
    PropertyRule{"UserAuxSendLPF1", "UserAuxSendLPF1", Int16, true, 0, 0},
    PropertyRule{"UserAuxSendLPF2", "UserAuxSendLPF2", Int16, true, 0, 0},
    PropertyRule{"UserAuxSendLPF3", "UserAuxSendLPF3", Int16, true, 0, 0},
    PropertyRule{"UserAuxSendHPF0", "UserAuxSendHPF0", Int16, true, 0, 0},
    PropertyRule{"UserAuxSendHPF1", "UserAuxSendHPF1", Int16, true, 0, 0},
    PropertyRule{"UserAuxSendHPF2", "UserAuxSendHPF2", Int16, true, 0, 0},
    PropertyRule{"UserAuxSendHPF3", "UserAuxSendHPF3", Int16, true, 0, 0},
    PropertyRule{"GameAuxSendVolume", "GameAuxSendVolume", Real64, true, 0, 0},
    PropertyRule{"GameAuxSendLPF", "GameAuxSendLPF", Int16, true, 0, 0},
    PropertyRule{"GameAuxSendHPF", "GameAuxSendHPF", Int16, true, 0, 0},
    PropertyRule{"OutputBusVolume", "OutputBusVolume", Real64, true, 0, 0},
    PropertyRule{"OutputBusLPF", "OutputBusLowpass", Int16, true, 0, 0},
    PropertyRule{"OutputBusHPF", "OutputBusHighpass", Int16, true, 0, 0},
    PropertyRule{"ReflectionBusVolume", "ReflectionsVolume", Real64, true, 0, 0},
    PropertyRule{"HDRBusThreshold", "HdrThreshold", Real64, true, 0, 0},
    PropertyRule{"HDRBusRatio", "HdrRatio", Real64, true, 100, 100},
    PropertyRule{"HDRBusReleaseTime", "HdrReleaseTime", Real64, true, 0, 0},
    PropertyRule{"HDRBusGameParamMin", "HdrOutputGameParameterMin", Real64, true, 0, 0},
    PropertyRule{"HDRBusGameParamMax", "HdrOutputGameParameterMax", Real64, true, 100, 100},
    PropertyRule{"HDRActiveRange", "HdrActiveRange", Real64, true, 12, 12},
    PropertyRule{"MidiTransposition", "MidiTransposition", Int32, false, 0, 0},
    PropertyRule{"MidiVelocityOffset", "MidiVelocityOffset", Int32, false, 0, 0},
};

}  // namespace

const PropertyRule* property_rule(std::string_view bank_name) {
    for (const PropertyRule& rule : kRules) {
        if (rule.bank == bank_name) {
            return &rule;
        }
    }
    return nullptr;
}

double rule_default(const PropertyRule& rule, PropOwner owner) noexcept {
    return owner == PropOwner::Bus ? rule.bus_default : rule.audio_default;
}

namespace {

bool is_filter(std::string_view wwise_name) {
    return wwise_name.find("pass") != std::string_view::npos || wwise_name.find("LPF") != std::string_view::npos ||
           wwise_name.find("HPF") != std::string_view::npos;
}

// Parameters that aren't AkPropIDs: the parameter table has its own entries.
struct ExtraParameter {
    std::string_view bank;
    std::string_view wwise;
    PropType type;
};

constexpr ExtraParameter kExtraParameters[] = {
    {"PlayMechanismSpecialTransitionsValue", "PlayMechanismSpecialTransitionsValue", PropType::Real64},
    {"BypassFX0", "BypassEffect0", PropType::Bool},
    {"BypassFX1", "BypassEffect1", PropType::Bool},
    {"BypassFX2", "BypassEffect2", PropType::Bool},
    {"BypassFX3", "BypassEffect3", PropType::Bool},
    {"BypassAllFX", "BypassEffect", PropType::Bool},
};

}  // namespace

std::optional<ParameterProperty> parameter_property(std::string_view param) {
    if (const PropertyRule* rule = property_rule(param)) {
        return ParameterProperty{std::string(rule->wwise), rule->type, rule->linked, is_filter(rule->wwise)};
    }
    for (const ExtraParameter& extra : kExtraParameters) {
        if (extra.bank == param) {
            return ParameterProperty{std::string(extra.wwise), extra.type, false, false};
        }
    }
    return std::nullopt;
}

}  // namespace wwtools::project
