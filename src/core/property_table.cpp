#include "core/property_table.h"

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
        return with([&](PropertyInfo& info) { info.range = ValueRange{min, max}; });
    }
    constexpr Row ref(ParamRef ref) const noexcept {
        return with([&](PropertyInfo& info) { info.ref = ref; });
    }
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

// The rows in the editor's order. Properties not listed go to a group by
// their prefix; fields not listed are only in the bank fields.
// Project names and types checked against .wwu files saved by the authoring
// tool 2019.2; defaults and ranges from its object definitions, the widest
// range of the objects that have the property.
constexpr PropertyInfo kTable[] = {
    prop("Volume", Main).label(Text::PropsVolumeDB).shown(Always).range(-200, 200).project("Volume", Real64).linked(),
    prop("BusVolume", Main).label(Text::PropsBusVolumeDB).range(-200, 200).project("BusVolume", Real64).linked(),
    prop("Pitch", Main).label(Text::PropsPitchCents).shown(Always).range(-2400, 2400).project("Pitch", Int32).linked(),
    prop("LPF", Main).label(Text::PropsLowPass).shown(Always).range(0, 100).project("Lowpass", Int16).linked(),
    prop("HPF", Main).label(Text::PropsHighPass).shown(Always).range(0, 100).project("Highpass", Int16).linked(),
    prop("LFE", Main),
    prop("MuteRatio", Main),
    prop("Loop", Main).label(Text::PropsLoops).shown(Sounds).fallback(1),  // the export writes LoopCount itself
    prop("InitialDelay", Main).label(Text::PropsInitialDelayS).range(0, 3600).project("InitialDelay", Real64).linked(),
    prop("PlaybackSpeed", Main).label(Text::ParamsPlaybackSpeed).range(0.25, 4).parameter("PlaybackSpeed", Real64),
    prop("DelayTime", Main).label(Text::PropsDelayMs),
    prop("TransitionTime", Main).label(Text::PropsTransitionMs),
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
        .linked(),
    field("ulPluginID", Conversion).label(Text::CommonCodec),

    field("StreamType", Streaming).label(Text::PropsStorage),
    field("bPrefetch", Streaming).label(Text::ParamsPrefetch),
    field("bNonCachable", Streaming).label(Text::ParamsNonCachable),
    field("bIsLanguageSpecific", Streaming).label(Text::ParamsLanguageSpecific),
    field("uInMemoryMediaSize", Streaming).label(Text::PropsInMemoryBytes),
    field("iLookAheadTime", Streaming).label(Text::ParamsLookAheadMs),

    prop("Priority", Optimization)
        .label(Text::PropsPriority)
        .shown(Nodes)
        .fallback(50)
        .range(0, 100)
        .project("Priority", Int16)
        .linked(),
    field("bPriorityOverrideParent", Optimization).label(Text::ParamsOwnPriority),
    prop("PriorityDistanceOffset", Optimization)
        .label(Text::PropsPriorityOffset)
        .fallback(-10)
        .range(-100, 100)
        .project("PriorityDistanceOffset", Int16)
        .linked(),
    field("bPriorityApplyDistFactor", Optimization).label(Text::ParamsPriorityByDistance),
    prop("MaxNumInstances", Optimization)
        .label(Text::PropsMaxInstances0NoLimit)
        .parameter("MaxSoundPerInstance", Int16),
    field("u16MaxNumInstance", Optimization).label(Text::PropsMaxInstances0NoLimit),
    field("bIgnoreParentMaxNumInst", Optimization).label(Text::ParamsOwnInstanceLimit),
    field("bIsMaxNumInstIgnoreParent", Optimization).label(Text::ParamsOwnInstanceLimit),  // buses
    field("bKillNewest", Optimization).label(Text::ParamsKillNewest),
    field("bUseVirtualBehavior", Optimization).label(Text::ParamsUseVirtualVoice),
    field("eBelowThresholdBehavior", Optimization).label(Text::PropsBelowVolumeThreshold),
    field("eVirtualQueueBehavior", Optimization).label(Text::PropsVirtualVoiceQueue),
    field("bIsVVoicesOptOverrideParent", Optimization).label(Text::ParamsOwnVirtualVoices),

    field("OverrideBusId", Routing).label(Text::CommonBus).ref(ParamRef::Bus),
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
    prop("GameAuxSendVolume", Routing)
        .label(Text::ParamsGameAuxSendVolume)
        .range(-200, 200)
        .project("GameAuxSendVolume", Real64)
        .linked(),
    prop("GameAuxSendLPF", Routing).range(0, 100).project("GameAuxSendLPF", Int16).linked(),
    prop("GameAuxSendHPF", Routing).range(0, 100).project("GameAuxSendHPF", Int16).linked(),
    field("bOverrideUserAuxSends", Routing).label(Text::ParamsOwnAuxSends),
    field("bHasAux", Routing).label(Text::ParamsHasAux),
    field("auxID", Routing).label(Text::ParamsAuxSend).ref(ParamRef::AuxBus).repeated(),
    field("bOverrideReflectionsAuxBus", Routing).label(Text::ParamsOwnReflectionsBus),
    field("reflectionsAuxBus", Routing).label(Text::ParamsReflectionsBus).ref(ParamRef::AuxBus),
    prop("ReflectionBusVolume", Routing).range(-200, 200).project("ReflectionsVolume", Real64).linked(),
    field("bIsOverrideParentFX", Routing).label(Text::ParamsOwnEffects),
    field("uNumFx", Routing).label(Text::ParamsEffectCount),
    prop("BypassFX0", Routing).parameter("BypassEffect0", Bool),
    prop("BypassFX1", Routing).parameter("BypassEffect1", Bool),
    prop("BypassFX2", Routing).parameter("BypassEffect2", Bool),
    prop("BypassFX3", Routing).parameter("BypassEffect3", Bool),
    prop("BypassAllFX", Routing).parameter("BypassEffect", Bool),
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

    field("bPositioningInfoOverrideParent", Positioning).label(Text::ParamsOwnPositioning),
    field("bHasListenerRelativeRouting", Positioning),
    field("ePannerType", Positioning).label(Text::ParamsPanner),
    field("e3DPositionType", Positioning).label(Text::ParamsPosition3D),
    field("eSpatializationMode", Positioning),
    field("bEnableAttenuation", Positioning).label(Text::ParamsDistanceAttenuation),
    prop("AttenuationID", Positioning).label(Text::CommonAttenuation),  // the export refers to the attenuation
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
    field("bHoldEmitterPosAndOrient", Positioning),
    field("bHoldListenerOrient", Positioning),
    field("bEnableDiffraction", Positioning),

    field("bOverrideMidiEventsBehavior", Midi),
    field("bOverrideMidiNoteTracking", Midi),
    field("bEnableMidiNoteTracking", Midi),
    field("bIsMidiBreakLoopOnNoteOff", Midi),
    field("bOverrideParentMidiTarget", Midi),
    field("bOverrideParentMidiTempo", Midi),
    field("bMidiTargetTypeBus", Midi),
    prop("MidiTransposition", Midi).range(-127, 127).project("MidiTransposition", Int32),
    prop("MidiVelocityOffset", Midi).range(-127, 127).project("MidiVelocityOffset", Int32),

    field("bOverrideHdrEnvelope", Other),
    field("bOverrideAnalysis", Other),
    field("bNormalizeLoudness", Other),
    field("bEnableEnvelope", Other),
    field("bIsHdrBus", Other),
    field("bHdrReleaseModeExponential", Other),
    field("bIsBackgroundMusic", Other),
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

std::string_view older_property_name(std::string_view name) noexcept {
    for (const auto& [renamed, older] : kRenamed) {
        if (renamed == name) {
            return older;
        }
    }
    return name;
}

}  // namespace wq
