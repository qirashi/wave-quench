#include "core/property_table.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace wq {
namespace {

using i18n::Text;
using enum ParamGroup;
using enum PropType;
using enum Shown;

// One entry of the table, written as a chain: prop("Volume", Main).range(...).
class Row {
public:
    constexpr Row(std::string_view name, ParamGroup group, PropSource source) noexcept {
        info_.name = name;
        info_.group = group;
        info_.source = source;
    }

    constexpr Row label(Text text) const noexcept {
        return with([&](PropertyInfo& info) { info.label = text; });
    }
    constexpr Row shown(Shown shown) const noexcept {
        return with([&](PropertyInfo& info) { info.shown = shown; });
    }
    constexpr Row fallback(double value) const noexcept { return defaults(value, value); }
    constexpr Row defaults(double audio, double bus) const noexcept {
        return with([&](PropertyInfo& info) {
            info.audio_default = audio;
            info.bus_default = bus;
        });
    }
    constexpr Row range(double min, double max) const noexcept {
        return with([&](PropertyInfo& info) { info.edit.range = ValueRange{min, max}; });
    }
    constexpr Row editor(Editor editor) const noexcept {
        return with([&](PropertyInfo& info) { info.edit.editor = editor; });
    }
    constexpr Row choices(std::span<const Choice> choices) const noexcept {
        return with([&](PropertyInfo& info) {
            info.edit.editor = Editor::Choice;
            info.edit.choices = choices;
        });
    }
    constexpr Row bus() const noexcept { return editor(Editor::Bus); }
    constexpr Row aux_bus() const noexcept { return editor(Editor::AuxBus); }
    constexpr Row repeated() const noexcept {
        return with([](PropertyInfo& info) { info.repeated = true; });
    }
    constexpr Row project(std::string_view name, PropType type) const noexcept {
        return with([&](PropertyInfo& info) {
            info.exported = PropExport::Property;
            info.project = {name, type, false};
        });
    }
    constexpr Row parameter(std::string_view name, PropType type) const noexcept {
        return with([&](PropertyInfo& info) {
            info.exported = PropExport::Parameter;
            info.project = {name, type, false};
        });
    }
    constexpr Row linked() const noexcept {
        return with([](PropertyInfo& info) { info.project.linked = true; });
    }
    constexpr Row rtpc(std::string_view name) const noexcept {
        return with([&](PropertyInfo& info) { info.rtpc_name = name; });
    }
    constexpr Row integer() const noexcept {
        return with([](PropertyInfo& info) { info.integer = true; });
    }
    constexpr Row ranged() const noexcept {
        return with([](PropertyInfo& info) { info.ranged = true; });
    }

    // The table is an array of PropertyInfo made of rows.
    constexpr operator PropertyInfo() const noexcept { return info_; }  // NOLINT(google-explicit-constructor)

private:
    template <class Change>
    constexpr Row with(Change change) const noexcept {
        Row row = *this;
        change(row.info_);
        return row;
    }

    PropertyInfo info_;
};

constexpr Row prop(std::string_view name, ParamGroup group) noexcept {
    return {name, group, PropSource::Bundle};
}

constexpr Row field(std::string_view name, ParamGroup group) noexcept {
    return {name, group, PropSource::Field};
}

// A field of one bit: yes or no.
constexpr Row flag(std::string_view name, ParamGroup group) noexcept {
    return field(name, group).editor(Editor::Flag);
}

// Map raw bank values to authoring labels and translation keys.
constexpr Choice kBelowThreshold[] = {
    {0, "Continue to play", Text::ChoiceContinueToPlay},
    {1, "Kill voice", Text::ChoiceKillVoice},
    {2, "Send to virtual voice", Text::ChoiceSendToVirtualVoice},
    {3, "Kill if finite else virtual", Text::ChoiceKillIfFiniteElseVirtual},
};
constexpr Choice kVirtualQueue[] = {
    {0, "Play from beginning", Text::ChoicePlayFromBeginning},
    {1, "Play from elapsed time", Text::ChoicePlayFromElapsedTime},
    {2, "Resume", Text::ChoiceResume},
};
constexpr Choice kPanner[] = {
    {0, "Direct speaker assignment", Text::ChoiceDirectSpeakerAssignment},
    {1, "Balance-Fade-Height", Text::ChoiceBalanceFadeHeight},
    {2, "Steering", Text::ChoiceSteering},
};
constexpr Choice kPosition3D[] = {
    {0, "Emitter", Text::ChoiceEmitter},
    {1, "Emitter with automation", Text::ChoiceEmitterWithAutomation},
    {2, "Listener with automation", Text::ChoiceListenerWithAutomation},
};
constexpr Choice kSpatialization[] = {
    {0, "None", Text::ChoiceNone},
    {1, "Position", Text::ChoicePosition},
    {2, "Position + Orientation", Text::ChoicePositionAndOrientation},  // since v127
};

// The rows in the editor's order. Properties not listed go to a group by
// their prefix; fields not listed are only in the bank fields.
// Project names and types checked against .wwu files saved by the authoring
// tool 2019.2; defaults and ranges from its object definitions, the widest
// range of the objects that have the property.
constexpr PropertyInfo kTable[] = {
    prop("Volume", Main)
        .label(Text::PropsVolumeDB)
        .shown(Always)
        .range(-200, 200)
        .project("Volume", Real64)
        .linked()
        .ranged(),
    prop("BusVolume", Main).label(Text::PropsBusVolumeDB).range(-200, 200).project("BusVolume", Real64).linked(),
    prop("Pitch", Main)
        .label(Text::PropsPitchCents)
        .shown(Always)
        .range(-2400, 2400)
        .project("Pitch", Int32)
        .linked()
        .ranged(),
    prop("LPF", Main).label(Text::PropsLowPass).shown(Always).range(0, 100).project("Lowpass", Int16).linked().ranged(),
    prop("HPF", Main)
        .label(Text::PropsHighPass)
        .shown(Always)
        .range(0, 100)
        .project("Highpass", Int16)
        .linked()
        .ranged(),
    prop("LFE", Main),
    prop("MuteRatio", Main),
    prop("Loop", Main).label(Text::PropsLoops).shown(Sounds).fallback(1).integer(),  // the export writes LoopCount
                                                                                     // itself
    prop("InitialDelay", Main)
        .label(Text::PropsInitialDelayS)
        .range(0, 3600)
        .project("InitialDelay", Real64)
        .linked()
        .ranged(),
    prop("PlaybackSpeed", Main).label(Text::ParamsPlaybackSpeed).range(0.25, 4).parameter("PlaybackSpeed", Real64),
    prop("DelayTime", Main).label(Text::PropsDelayMs).integer(),
    prop("TransitionTime", Main).label(Text::PropsTransitionMs).integer(),
    prop("Probability", Main).label(Text::PropsProbability),
    prop("LoopStart", Main),
    prop("LoopEnd", Main),
    prop("TrimInTime", Main),
    prop("TrimOutTime", Main),
    prop("FadeInTime", Main),
    prop("FadeOutTime", Main),
    prop("FadeInCurve", Main),
    prop("FadeOutCurve", Main),
    prop("LoopCrossfadeDuration", Main),
    prop("CrossfadeUpCurve", Main),
    prop("CrossfadeDownCurve", Main),

    prop("MakeUpGain", Conversion)
        .label(Text::PropsMakeUpGainDB)
        .shown(Nodes)
        .range(-200, 200)
        .project("MakeUpGain", Real64)
        .linked()
        .ranged(),
    field("ulPluginID", Conversion).label(Text::CommonCodec),

    field("StreamType", Streaming).label(Text::PropsStorage),
    flag("bPrefetch", Streaming).label(Text::ParamsPrefetch),
    flag("bNonCachable", Streaming).label(Text::ParamsNonCachable),
    flag("bIsLanguageSpecific", Streaming).label(Text::ParamsLanguageSpecific),
    field("uInMemoryMediaSize", Streaming).label(Text::PropsInMemoryBytes),
    field("iLookAheadTime", Streaming).label(Text::ParamsLookAheadMs),

    prop("Priority", Optimization)
        .label(Text::PropsPriority)
        .shown(Nodes)
        .fallback(50)
        .range(0, 100)
        .project("Priority", Int16)
        .linked(),
    flag("bPriorityOverrideParent", Optimization).label(Text::ParamsOwnPriority),
    prop("PriorityDistanceOffset", Optimization)
        .label(Text::PropsPriorityOffset)
        .fallback(-10)
        .range(-100, 100)
        .project("PriorityDistanceOffset", Int16)
        .linked(),
    flag("bPriorityApplyDistFactor", Optimization).label(Text::ParamsPriorityByDistance),
    prop("MaxNumInstances", Optimization)
        .label(Text::PropsMaxInstances0NoLimit)
        .parameter("MaxSoundPerInstance", Int16),
    field("u16MaxNumInstance", Optimization).label(Text::PropsMaxInstances0NoLimit),
    flag("bIgnoreParentMaxNumInst", Optimization).label(Text::ParamsOwnInstanceLimit),
    flag("bIsMaxNumInstIgnoreParent", Optimization).label(Text::ParamsOwnInstanceLimit),  // buses
    flag("bKillNewest", Optimization).label(Text::ParamsKillNewest),
    flag("bUseVirtualBehavior", Optimization).label(Text::ParamsUseVirtualVoice),
    field("eBelowThresholdBehavior", Optimization).label(Text::PropsBelowVolumeThreshold).choices(kBelowThreshold),
    field("eVirtualQueueBehavior", Optimization).label(Text::PropsVirtualVoiceQueue).choices(kVirtualQueue),
    flag("bIsVVoicesOptOverrideParent", Optimization).label(Text::ParamsOwnVirtualVoices),

    field("OverrideBusId", Routing).label(Text::CommonBus).bus(),
    prop("OutputBusVolume", Routing)
        .label(Text::ParamsOutputBusVolume)
        .range(-200, 200)
        .project("OutputBusVolume", Real64)
        .linked(),
    prop("OutputBusLPF", Routing)
        .label(Text::ParamsOutputBusLpf)
        .range(0, 100)
        .project("OutputBusLowpass", Int16)
        .linked(),
    prop("OutputBusHPF", Routing)
        .label(Text::ParamsOutputBusHpf)
        .range(0, 100)
        .project("OutputBusHighpass", Int16)
        .linked(),
    prop("OutputBusHSF", Routing).range(-200, 200),
    prop("GameAuxSendVolume", Routing)
        .label(Text::ParamsGameAuxSendVolume)
        .range(-200, 200)
        .project("GameAuxSendVolume", Real64)
        .linked(),
    prop("GameAuxSendLPF", Routing).range(0, 100).project("GameAuxSendLPF", Int16).linked(),
    prop("GameAuxSendHPF", Routing).range(0, 100).project("GameAuxSendHPF", Int16).linked(),
    prop("GameAuxSendHSF", Routing).range(-200, 200),
    flag("bOverrideUserAuxSends", Routing).label(Text::ParamsOwnAuxSends),
    flag("bHasAux", Routing).label(Text::ParamsHasAux),
    field("auxID", Routing).label(Text::ParamsAuxSend).aux_bus().repeated(),
    flag("bOverrideReflectionsAuxBus", Routing).label(Text::ParamsOwnReflectionsBus),
    field("reflectionsAuxBus", Routing).label(Text::ParamsReflectionsBus).aux_bus(),
    prop("ReflectionBusVolume", Routing).range(-200, 200).project("ReflectionsVolume", Real64).linked(),
    flag("bIsOverrideParentFX", Routing).label(Text::ParamsOwnEffects),
    field("uNumFx", Routing).label(Text::ParamsEffectCount),
    prop("BypassFX0", Routing).editor(Editor::Flag).parameter("BypassEffect0", Bool),
    prop("BypassFX1", Routing).editor(Editor::Flag).parameter("BypassEffect1", Bool),
    prop("BypassFX2", Routing).editor(Editor::Flag).parameter("BypassEffect2", Bool),
    prop("BypassFX3", Routing).editor(Editor::Flag).parameter("BypassEffect3", Bool),
    prop("BypassAllFX", Routing).editor(Editor::Flag).parameter("BypassEffect", Bool),
    prop("UserAuxSendVolume0", Routing).range(-200, 200).project("UserAuxSendVolume0", Real64).linked(),
    prop("UserAuxSendVolume1", Routing).range(-200, 200).project("UserAuxSendVolume1", Real64).linked(),
    prop("UserAuxSendVolume2", Routing).range(-200, 200).project("UserAuxSendVolume2", Real64).linked(),
    prop("UserAuxSendVolume3", Routing).range(-200, 200).project("UserAuxSendVolume3", Real64).linked(),
    prop("UserAuxSendLPF0", Routing).range(0, 100).project("UserAuxSendLPF0", Int16).linked(),
    prop("UserAuxSendLPF1", Routing).range(0, 100).project("UserAuxSendLPF1", Int16).linked(),
    prop("UserAuxSendLPF2", Routing).range(0, 100).project("UserAuxSendLPF2", Int16).linked(),
    prop("UserAuxSendLPF3", Routing).range(0, 100).project("UserAuxSendLPF3", Int16).linked(),
    prop("UserAuxSendHPF0", Routing).range(0, 100).project("UserAuxSendHPF0", Int16).linked(),
    prop("UserAuxSendHPF1", Routing).range(0, 100).project("UserAuxSendHPF1", Int16).linked(),
    prop("UserAuxSendHPF2", Routing).range(0, 100).project("UserAuxSendHPF2", Int16).linked(),
    prop("UserAuxSendHPF3", Routing).range(0, 100).project("UserAuxSendHPF3", Int16).linked(),

    flag("bPositioningInfoOverrideParent", Positioning).label(Text::ParamsOwnPositioning),
    flag("bHasListenerRelativeRouting", Positioning),
    field("ePannerType", Positioning).label(Text::ParamsPanner).choices(kPanner),
    field("e3DPositionType", Positioning).label(Text::ParamsPosition3D).choices(kPosition3D),
    field("eSpatializationMode", Positioning).label(Text::ParamsSpatialization3D).choices(kSpatialization),
    flag("bEnableAttenuation", Positioning).label(Text::ParamsDistanceAttenuation),
    prop("AttenuationID", Positioning)
        .label(Text::CommonAttenuation)
        .integer(),  // the export refers to the attenuation
    prop("AttenuationDistanceScaling", Positioning).fallback(1).range(0.01, 100),
    prop("CenterPCT", Positioning)
        .label(Text::PropsCenter)
        .defaults(0, 100)
        .range(0, 100)
        .project("CenterPercentage", Int32)
        .linked(),
    prop("PAN_LR", Positioning),  // the 2D panner, written by the export with the positioning
    prop("PAN_FR", Positioning),
    prop("PAN_UD", Positioning),
    prop("PositioningTypeBlend", Positioning)
        .fallback(100)
        .range(0, 100)
        .project("SpeakerPanning3DSpatializationMix", Int32),
    flag("bHoldEmitterPosAndOrient", Positioning),
    flag("bHoldListenerOrient", Positioning),
    flag("bEnableDiffraction", Positioning),

    flag("bOverrideMidiEventsBehavior", Midi),
    flag("bOverrideMidiNoteTracking", Midi),
    flag("bEnableMidiNoteTracking", Midi),
    flag("bIsMidiBreakLoopOnNoteOff", Midi),
    flag("bOverrideParentMidiTarget", Midi),
    flag("bOverrideParentMidiTempo", Midi),
    flag("bMidiTargetTypeBus", Midi),
    prop("MidiTransposition", Midi).range(-127, 127).project("MidiTransposition", Int32),
    prop("MidiVelocityOffset", Midi).range(-127, 127).project("MidiVelocityOffset", Int32),

    flag("bOverrideHdrEnvelope", Other),
    flag("bOverrideAnalysis", Other),
    flag("bNormalizeLoudness", Other),
    flag("bEnableEnvelope", Other),
    flag("bIsHdrBus", Other),
    flag("bHdrReleaseModeExponential", Other),
    flag("bIsBackgroundMusic", Other),
    field("RecoveryTime", Other),
    field("fMaxDuckVolume", Other),
    prop("HDRBusThreshold", Other).range(-96, 96).project("HdrThreshold", Real64).linked(),
    prop("HDRBusRatio", Other).fallback(100).range(1, 100).project("HdrRatio", Real64).linked(),
    prop("HDRBusReleaseTime", Other).range(0, 20).project("HdrReleaseTime", Real64).linked(),
    prop("HDRBusGameParamMin", Other).range(-100, 100).project("HdrOutputGameParameterMin", Real64).linked(),
    prop("HDRBusGameParamMax", Other)
        .fallback(100)
        .range(-100, 100)
        .project("HdrOutputGameParameterMax", Real64)
        .linked(),
    prop("HDRActiveRange", Other).fallback(12).range(0, 96).project("HdrActiveRange", Real64).linked(),
    prop("PlayMechanismSpecialTransitionsValue", Other).parameter("PlayMechanismSpecialTransitionsValue", Real64),
};

constexpr Choice kModulatorScope[] = {
    {0, "Voice", Text::ChoiceVoice},
    {1, "Note or Event", Text::ChoiceNoteOrEvent},
    {2, "Game Object", Text::ChoiceGameObject},  // LFO only
    {3, "Global", Text::ChoiceGlobal},           // LFO only
};
constexpr Choice kLfoWaveform[] = {
    {0, "Sine", Text::ChoiceSine},    {1, "Triangle", Text::ChoiceTriangle}, {2, "Square", Text::ChoiceSquare},
    {3, "Saw up", Text::ChoiceSawUp}, {4, "Saw down", Text::ChoiceSawDown},  {5, "Random", Text::ChoiceRandom},
};
constexpr Choice kEnvelopeTrigger[] = {
    {1, "Play", Text::ChoicePlay},
    {2, "Note-Off", Text::ChoiceNoteOff},
};

// Properties of the modulators, as the property editor shows them for each
// kind; defaults, ranges and project names from the object definitions of
// the authoring tool 2019.2 (ModulatorLfo, ModulatorEnvelope, ModulatorTime).
constexpr PropertyInfo kModulatorTable[] = {
    prop("Scope", Main)
        .label(Text::ModulatorScope)
        .shown(Always)
        .fallback(1)
        .choices(kModulatorScope)
        .project("ModulatorScope", Int32),

    prop("Lfo_Depth", Main)
        .label(Text::ModulatorLfoDepth)
        .shown(Lfo)
        .fallback(100)
        .range(0, 100)
        .project("LfoDepth", Real64)
        .rtpc("ModulatorLfoDepth"),
    prop("Lfo_Frequency", Main)
        .label(Text::ModulatorLfoFrequency)
        .shown(Lfo)
        .fallback(1)
        .range(0, 20000)
        .project("LfoFrequency", Real64)
        .rtpc("ModulatorLfoFrequency"),
    prop("Lfo_Waveform", Main)
        .label(Text::ModulatorLfoWaveform)
        .shown(Lfo)
        .choices(kLfoWaveform)
        .project("LfoWaveform", Int32)
        .rtpc("ModulatorLfoWaveform"),
    prop("Lfo_Smoothing", Main)
        .label(Text::ModulatorLfoSmoothing)
        .shown(Lfo)
        .range(0, 100)
        .project("LfoSmoothing", Real64)
        .rtpc("ModulatorLfoSmoothing"),
    prop("Lfo_PWM", Main)
        .label(Text::ModulatorLfoPwm)
        .shown(Lfo)
        .fallback(50)
        .range(0, 100)
        .project("LfoPWM", Real64)
        .rtpc("ModulatorLfoPWM"),
    prop("Lfo_Attack", Main)
        .label(Text::ModulatorLfoAttack)
        .shown(Lfo)
        .range(0, 100000)
        .project("LfoAttack", Real64)
        .rtpc("ModulatorLfoAttack"),
    prop("Lfo_InitialPhase", Main)
        .label(Text::ModulatorLfoInitialPhase)
        .shown(Lfo)
        .range(-180, 180)
        .project("LfoInitialPhase", Real64)
        .rtpc("ModulatorLfoInitialPhase"),

    prop("Envelope_AttackTime", Main)
        .label(Text::ModulatorEnvelopeAttackTime)
        .shown(Envelope)
        .fallback(0.2)
        .range(0, 10000)
        .project("EnvelopeAttackTime", Real64)
        .rtpc("ModulatorEnvelopeAttackTime"),
    prop("Envelope_AttackCurve", Main)
        .label(Text::ModulatorEnvelopeAttackCurve)
        .shown(Envelope)
        .fallback(50)
        .range(0, 100)
        .project("EnvelopeAttackCurve", Real64)
        .rtpc("ModulatorEnvelopeAttackCurve"),
    prop("Envelope_DecayTime", Main)
        .label(Text::ModulatorEnvelopeDecayTime)
        .shown(Envelope)
        .fallback(0.2)
        .range(0, 10000)
        .project("EnvelopeDecayTime", Real64)
        .rtpc("ModulatorEnvelopeDecayTime"),
    prop("Envelope_SustainLevel", Main)
        .label(Text::ModulatorEnvelopeSustainLevel)
        .shown(Envelope)
        .fallback(100)
        .range(0, 100)
        .project("EnvelopeSustainLevel", Real64)
        .rtpc("ModulatorEnvelopeSustainLevel"),
    prop("Envelope_SustainTime", Main)
        .label(Text::ModulatorEnvelopeSustainTime)
        .shown(Envelope)
        .range(0, 10000)
        .project("EnvelopeSustainTime", Real64)
        .rtpc("ModulatorEnvelopeSustainTime"),
    prop("Envelope_ReleaseTime", Main)
        .label(Text::ModulatorEnvelopeReleaseTime)
        .shown(Envelope)
        .fallback(0.5)
        .range(0, 10000)
        .project("EnvelopeReleaseTime", Real64)
        .rtpc("ModulatorEnvelopeReleaseTime"),
    prop("Envelope_TriggerOn", Main)
        .label(Text::ModulatorEnvelopeTriggerOn)
        .shown(Envelope)
        .fallback(1)
        .choices(kEnvelopeTrigger)
        .project("EnvelopeTriggerOn", Int32),
    prop("Envelope_StopPlayback", Main)
        .label(Text::ModulatorEnvelopeStopPlayback)
        .shown(Envelope)
        .fallback(1)
        .editor(Editor::Flag)
        .project("EnvelopeStopPlayback", Bool),

    prop("Time_Duration", Main)
        .label(Text::ModulatorTimeDuration)
        .shown(Time)
        .fallback(1)
        .range(0.1, 100)
        .project("TimeModDuration", Real64),
    prop("Time_Loops", Main)
        .label(Text::ModulatorTimeLoops)
        .shown(Time)
        .fallback(1)
        .range(0, 100)
        .integer()
        .project("TimeModLoops", Int32),
    prop("Time_PlaybackRate", Main)
        .label(Text::ModulatorTimePlaybackRate)
        .shown(Time)
        .fallback(1)
        .range(0.25, 4)
        .project("TimeModPlaybackRate", Real64)
        .rtpc("ModulatorTimePlaybackSpeed")
        .ranged(),
    prop("Time_InitialDelay", Main)
        .label(Text::ModulatorTimeInitialDelay)
        .shown(Time)
        .range(0, 4)
        .project("TimeModInitialDelay", Real64)
        .rtpc("ModulatorTimeInitialDelay")
        .ranged(),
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

}  // namespace

std::span<const PropertyInfo> property_table() noexcept {
    return kTable;
}

const PropertyInfo* property_info(std::string_view bank_name) noexcept {
    bank_name = older_property_name(bank_name);
    for (const PropertyInfo& info : kTable) {
        if (info.name == bank_name) {
            return &info;
        }
    }
    return nullptr;
}

std::span<const PropertyInfo> modulator_property_table() noexcept {
    return kModulatorTable;
}

const PropertyInfo* modulator_property_info(std::string_view bank_name) noexcept {
    const auto found = std::ranges::find(kModulatorTable, bank_name, &PropertyInfo::name);
    return found == std::end(kModulatorTable) ? nullptr : &*found;
}

const PropertyInfo* modulator_parameter_info(std::string_view rtpc_param) noexcept {
    if (rtpc_param.empty()) {
        return nullptr;
    }
    const auto found = std::ranges::find(kModulatorTable, rtpc_param, &PropertyInfo::rtpc_name);
    return found == std::end(kModulatorTable) ? nullptr : &*found;
}

std::string_view older_property_name(std::string_view name) noexcept {
    for (const auto& [renamed, older] : kRenamed) {
        if (renamed == name) {
            return older;
        }
    }
    return name;
}

}  // namespace wq
