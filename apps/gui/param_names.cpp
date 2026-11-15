#include "param_names.h"

#include "gui_text.h"

#include <array>
#include <utility>

namespace wq::gui {
namespace {

constexpr auto kLabels = std::to_array<std::pair<std::string_view, Text>>({
    // properties
    {"Volume", Text::PropsVolumeDB},
    {"Pitch", Text::PropsPitchCents},
    {"LPF", Text::PropsLowPass},
    {"HPF", Text::PropsHighPass},
    {"BusVolume", Text::PropsBusVolumeDB},
    {"MakeUpGain", Text::PropsMakeUpGainDB},
    {"Priority", Text::PropsPriority},
    {"PriorityDistanceOffset", Text::PropsPriorityOffset},
    {"DelayTime", Text::PropsDelayMs},
    {"TransitionTime", Text::PropsTransitionMs},
    {"Loop", Text::PropsLoops},
    {"InitialDelay", Text::PropsInitialDelayS},
    {"PlaybackSpeed", Text::ParamsPlaybackSpeed},
    {"CenterPCT", Text::PropsCenter},
    {"Positioning_CenterPercent", Text::PropsCenter},  // v146+
    {"AttenuationID", Text::CommonAttenuation},
    {"Probability", Text::PropsProbability},
    {"MaxNumInstances", Text::PropsMaxInstances0NoLimit},
    {"OutputBusVolume", Text::ParamsOutputBusVolume},
    {"OutputBusLPF", Text::ParamsOutputBusLpf},
    {"OutputBusHPF", Text::ParamsOutputBusHpf},
    {"GameAuxSendVolume", Text::ParamsGameAuxSendVolume},
    // fields
    {"ulPluginID", Text::CommonCodec},
    {"StreamType", Text::PropsStorage},
    {"bPrefetch", Text::ParamsPrefetch},
    {"bNonCachable", Text::ParamsNonCachable},
    {"bIsLanguageSpecific", Text::ParamsLanguageSpecific},
    {"uInMemoryMediaSize", Text::PropsInMemoryBytes},
    {"iLookAheadTime", Text::ParamsLookAheadMs},
    {"bPriorityOverrideParent", Text::ParamsOwnPriority},
    {"bPriorityApplyDistFactor", Text::ParamsPriorityByDistance},
    {"u16MaxNumInstance", Text::PropsMaxInstances0NoLimit},
    {"bIgnoreParentMaxNumInst", Text::ParamsOwnInstanceLimit},
    {"bIsMaxNumInstIgnoreParent", Text::ParamsOwnInstanceLimit},
    {"bKillNewest", Text::ParamsKillNewest},
    {"bUseVirtualBehavior", Text::ParamsUseVirtualVoice},
    {"eBelowThresholdBehavior", Text::PropsBelowVolumeThreshold},
    {"eVirtualQueueBehavior", Text::PropsVirtualVoiceQueue},
    {"bIsVVoicesOptOverrideParent", Text::ParamsOwnVirtualVoices},
    {"OverrideBusId", Text::CommonBus},
    {"bOverrideUserAuxSends", Text::ParamsOwnAuxSends},
    {"bHasAux", Text::ParamsHasAux},
    {"auxID", Text::ParamsAuxSend},
    {"bOverrideReflectionsAuxBus", Text::ParamsOwnReflectionsBus},
    {"reflectionsAuxBus", Text::ParamsReflectionsBus},
    {"bIsOverrideParentFX", Text::ParamsOwnEffects},
    {"uNumFx", Text::ParamsEffectCount},
    {"bPositioningInfoOverrideParent", Text::ParamsOwnPositioning},
    {"ePannerType", Text::ParamsPanner},
    {"e3DPositionType", Text::ParamsPosition3D},
    {"bEnableAttenuation", Text::ParamsDistanceAttenuation},
});

}  // namespace

QString param_label(std::string_view name) {
    for (const auto& [key, text] : kLabels) {
        if (key == name) {
            return tx(text);
        }
    }
    return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

QString group_title(wq::ParamGroup group) {
    switch (group) {
        case wq::ParamGroup::Main: return tx(Text::ParamsGroupMain);
        case wq::ParamGroup::Conversion: return tx(Text::ParamsGroupConversion);
        case wq::ParamGroup::Streaming: return tx(Text::ParamsGroupStreaming);
        case wq::ParamGroup::Optimization: return tx(Text::ParamsGroupOptimization);
        case wq::ParamGroup::Routing: return tx(Text::ParamsGroupRouting);
        case wq::ParamGroup::Positioning: return tx(Text::ParamsGroupPositioning);
        case wq::ParamGroup::Midi: return tx(Text::ParamsGroupMidi);
        case wq::ParamGroup::Other: return tx(Text::ParamsGroupOther);
    }
    return {};
}

}  // namespace wq::gui
