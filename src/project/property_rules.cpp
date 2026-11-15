#include "project/property_rules.h"

#include <array>
#include <cmath>
#include <utility>

namespace wq::project {
namespace {

using enum PropType;

// Names and types checked against .wwu files saved by the authoring tool 2019.2;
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

// AkPropID names of v146+ banks that differ from the older names used here
// (state and RTPC parameters take AkPropIDs there too).
constexpr std::pair<std::string_view, std::string_view> kRenamed[] = {
    {"Positioning_CenterPercent", "CenterPCT"},
    {"Positioning_TypeBlend", "PositioningTypeBlend"},
    {"Positioning_Pan_X_2D", "Position_PAN_X_2D"},
    {"Positioning_Pan_Y_2D", "Position_PAN_Y_2D"},
    {"BypassFX", "BypassFX0"},  // the slot is in the high byte of the id: 0x30 is the first
};

std::string_view older_name(std::string_view name) {
    for (const auto& [renamed, older] : kRenamed) {
        if (renamed == name) {
            return older;
        }
    }
    return name;
}

}  // namespace

const PropertyRule* property_rule(std::string_view bank_name) {
    bank_name = older_name(bank_name);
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

bool is_filter(std::string_view project_name) {
    return project_name.find("pass") != std::string_view::npos || project_name.find("LPF") != std::string_view::npos ||
           project_name.find("HPF") != std::string_view::npos;
}

// Parameters that aren't AkPropIDs: the parameter table has its own entries.
struct ExtraParameter {
    std::string_view bank;
    std::string_view project;
    PropType type;
};

constexpr ExtraParameter kExtraParameters[] = {
    {"PlayMechanismSpecialTransitionsValue", "PlayMechanismSpecialTransitionsValue", PropType::Real64},
    {"BypassFX0", "BypassEffect0", PropType::Bool},
    {"BypassFX1", "BypassEffect1", PropType::Bool},
    {"BypassFX2", "BypassEffect2", PropType::Bool},
    {"BypassFX3", "BypassEffect3", PropType::Bool},
    {"BypassAllFX", "BypassEffect", PropType::Bool},
    {"MaxNumInstances", "MaxSoundPerInstance", PropType::Int16},
    {"PlaybackSpeed", "PlaybackSpeed", PropType::Real64},  // music objects
    // RTPCs on modulators (their own parameter table).
    {"ModulatorLfoDepth", "LfoDepth", PropType::Real64},
    {"ModulatorLfoAttack", "LfoAttack", PropType::Real64},
    {"ModulatorLfoFrequency", "LfoFrequency", PropType::Real64},
    {"ModulatorLfoWaveform", "LfoWaveform", PropType::Int32},
    {"ModulatorLfoSmoothing", "LfoSmoothing", PropType::Real64},
    {"ModulatorLfoPWM", "LfoPWM", PropType::Real64},
    {"ModulatorLfoInitialPhase", "LfoInitialPhase", PropType::Real64},
    {"ModulatorEnvelopeAttackTime", "EnvelopeAttackTime", PropType::Real64},
    {"ModulatorEnvelopeAttackCurve", "EnvelopeAttackCurve", PropType::Real64},
    {"ModulatorEnvelopeDecayTime", "EnvelopeDecayTime", PropType::Real64},
    {"ModulatorEnvelopeSustainLevel", "EnvelopeSustainLevel", PropType::Real64},
    {"ModulatorEnvelopeSustainTime", "EnvelopeSustainTime", PropType::Real64},
    {"ModulatorEnvelopeReleaseTime", "EnvelopeReleaseTime", PropType::Real64},
    {"ModulatorTimePlaybackSpeed", "TimeModPlaybackRate", PropType::Real64},
    {"ModulatorTimeInitialDelay", "TimeModInitialDelay", PropType::Real64},
};

// Properties of modulators: names of AkModulatorPropID; defaults from WObjects.xml.
struct ModulatorRule {
    std::string_view bank;
    std::string_view project;
    PropType type;
    double default_value;
};

constexpr ModulatorRule kModulatorProps[] = {
    {"Scope", "ModulatorScope", PropType::Int32, 1},
    {"Envelope_StopPlayback", "EnvelopeStopPlayback", PropType::Bool, 1},
    {"Lfo_Depth", "LfoDepth", PropType::Real64, 100},
    {"Lfo_Attack", "LfoAttack", PropType::Real64, 0},
    {"Lfo_Frequency", "LfoFrequency", PropType::Real64, 1},
    {"Lfo_Waveform", "LfoWaveform", PropType::Int32, 0},
    {"Lfo_Smoothing", "LfoSmoothing", PropType::Real64, 0},
    {"Lfo_PWM", "LfoPWM", PropType::Real64, 50},
    {"Lfo_InitialPhase", "LfoInitialPhase", PropType::Real64, 0},
    {"Envelope_AttackTime", "EnvelopeAttackTime", PropType::Real64, 0.2},
    {"Envelope_AttackCurve", "EnvelopeAttackCurve", PropType::Real64, 50},
    {"Envelope_DecayTime", "EnvelopeDecayTime", PropType::Real64, 0.2},
    {"Envelope_SustainLevel", "EnvelopeSustainLevel", PropType::Real64, 100},
    {"Envelope_SustainTime", "EnvelopeSustainTime", PropType::Real64, 0},
    {"Envelope_ReleaseTime", "EnvelopeReleaseTime", PropType::Real64, 0.5},
    {"Envelope_TriggerOn", "EnvelopeTriggerOn", PropType::Int32, 1},
    {"Time_Duration", "TimeModDuration", PropType::Real64, 1},
    {"Time_Loops", "TimeModLoops", PropType::Int32, 1},
    {"Time_PlaybackRate", "TimeModPlaybackRate", PropType::Real64, 1},
    {"Time_InitialDelay", "TimeModInitialDelay", PropType::Real64, 0},
};

}  // namespace

std::optional<ParameterProperty> parameter_property(std::string_view param) {
    if (const PropertyRule* rule = property_rule(param)) {
        return ParameterProperty{std::string(rule->project), rule->type, rule->linked, is_filter(rule->project)};
    }
    param = older_name(param);
    for (const ExtraParameter& extra : kExtraParameters) {
        if (extra.bank == param) {
            return ParameterProperty{std::string(extra.project), extra.type, false, false};
        }
    }
    return std::nullopt;
}

std::optional<ParameterProperty> panner_parameter(std::int64_t, std::string_view param) {
    param = older_name(param);
    if (param == "Position_PAN_X_2D") {
        return ParameterProperty{"PanX", PropType::Real64, false, false};
    }
    if (param == "Position_PAN_Y_2D") {
        return ParameterProperty{"PanY", PropType::Real64, false, false};
    }
    return std::nullopt;
}

PropValue typed_value(PropType type, double value) {
    switch (type) {
        case PropType::Bool: return value != 0;
        case PropType::Int16:
        case PropType::Int32:
        case PropType::Uint32: return static_cast<std::int64_t>(std::lround(value));
        case PropType::Real32:
        case PropType::Real64: return value;
        case PropType::String: break;  // no string comes from a number
    }
    return value;
}

std::optional<ModulatorProperty> modulator_property(std::string_view bank_name) {
    for (const ModulatorRule& rule : kModulatorProps) {
        if (rule.bank == bank_name) {
            return ModulatorProperty{std::string(rule.project), rule.type, rule.default_value};
        }
    }
    return std::nullopt;
}

}  // namespace wq::project
