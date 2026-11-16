#include "project/property_rules.h"

#include <cmath>

namespace wq::project {
namespace {

bool is_filter(std::string_view project_name) {
    return project_name.find("pass") != std::string_view::npos || project_name.find("LPF") != std::string_view::npos ||
           project_name.find("HPF") != std::string_view::npos;
}

// RTPCs on modulators: parameters of their own table, not AkPropIDs.
struct ModulatorParameter {
    std::string_view bank;
    std::string_view project;
    PropType type;
};

constexpr ModulatorParameter kModulatorParameters[] = {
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

const PropertyInfo* exported_property(std::string_view bank_name) {
    const PropertyInfo* info = property_info(bank_name);
    return info && info->exported == PropExport::Property ? info : nullptr;
}

std::optional<ParameterProperty> parameter_property(std::string_view param) {
    if (const PropertyInfo* info = property_info(param); info && info->exported != PropExport::None) {
        const ProjectProperty& project = info->project;
        const bool filter = info->exported == PropExport::Property && is_filter(project.name);
        return ParameterProperty{std::string(project.name), project.type, project.linked, filter};
    }
    for (const ModulatorParameter& modulator : kModulatorParameters) {
        if (modulator.bank == param) {
            return ParameterProperty{std::string(modulator.project), modulator.type, false, false};
        }
    }
    return std::nullopt;
}

std::optional<ParameterProperty> panner_parameter(std::int64_t, std::string_view param) {
    param = older_property_name(param);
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
