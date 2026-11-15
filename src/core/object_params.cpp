#include "core/object_params.h"

#include "core/bank_view.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>

#include <algorithm>
#include <array>
#include <string_view>

namespace wq {
namespace {

// The objects that show a property the bank leaves out, with its default.
enum class Shown : std::uint8_t { InBank, Always, Nodes, Sounds };

struct ParamInfo {
    std::string_view name;
    ParamGroup group;
    bool property;
    Shown shown = Shown::InBank;
    double fallback = 0;
    ParamRef ref = ParamRef::None;
    bool repeated = false;  // every field of the name, numbered
};

using enum ParamGroup;

// The rows in their order. Properties not listed go to a group by their
// prefix; fields not listed are only in the bank fields.
constexpr auto kParams = std::to_array<ParamInfo>({
    {"Volume", Main, true, Shown::Always},
    {"BusVolume", Main, true},
    {"Pitch", Main, true, Shown::Always},
    {"LPF", Main, true, Shown::Always},
    {"HPF", Main, true, Shown::Always},
    {"LFE", Main, true},
    {"MuteRatio", Main, true},
    {"Loop", Main, true, Shown::Sounds, 1},
    {"InitialDelay", Main, true},
    {"PlaybackSpeed", Main, true},
    {"DelayTime", Main, true},
    {"TransitionTime", Main, true},
    {"Probability", Main, true},
    {"LoopStart", Main, true},
    {"LoopEnd", Main, true},
    {"TrimInTime", Main, true},
    {"TrimOutTime", Main, true},
    {"FadeInTime", Main, true},
    {"FadeOutTime", Main, true},
    {"FadeInCurve", Main, true},
    {"FadeOutCurve", Main, true},
    {"LoopCrossfadeDuration", Main, true},
    {"CrossfadeUpCurve", Main, true},
    {"CrossfadeDownCurve", Main, true},

    {"MakeUpGain", Conversion, true, Shown::Nodes},
    {"ulPluginID", Conversion, false},

    {"StreamType", Streaming, false},
    {"bPrefetch", Streaming, false},
    {"bNonCachable", Streaming, false},
    {"bIsLanguageSpecific", Streaming, false},
    {"uInMemoryMediaSize", Streaming, false},
    {"iLookAheadTime", Streaming, false},

    {"Priority", Optimization, true, Shown::Nodes, 50},
    {"bPriorityOverrideParent", Optimization, false},
    {"PriorityDistanceOffset", Optimization, true},
    {"bPriorityApplyDistFactor", Optimization, false},
    {"MaxNumInstances", Optimization, true},
    {"u16MaxNumInstance", Optimization, false},
    {"bIgnoreParentMaxNumInst", Optimization, false},
    {"bIsMaxNumInstIgnoreParent", Optimization, false},  // buses
    {"bKillNewest", Optimization, false},
    {"bUseVirtualBehavior", Optimization, false},
    {"eBelowThresholdBehavior", Optimization, false},
    {"eVirtualQueueBehavior", Optimization, false},
    {"bIsVVoicesOptOverrideParent", Optimization, false},

    {"OverrideBusId", Routing, false, Shown::InBank, 0, ParamRef::Bus},
    {"OutputBusVolume", Routing, true},
    {"OutputBusLPF", Routing, true},
    {"OutputBusHPF", Routing, true},
    {"GameAuxSendVolume", Routing, true},
    {"GameAuxSendLPF", Routing, true},
    {"GameAuxSendHPF", Routing, true},
    {"bOverrideUserAuxSends", Routing, false},
    {"bHasAux", Routing, false},
    {"auxID", Routing, false, Shown::InBank, 0, ParamRef::AuxBus, true},
    {"bOverrideReflectionsAuxBus", Routing, false},
    {"reflectionsAuxBus", Routing, false, Shown::InBank, 0, ParamRef::AuxBus},
    {"ReflectionBusVolume", Routing, true},
    {"bIsOverrideParentFX", Routing, false},
    {"uNumFx", Routing, false},
    {"BypassFX", Routing, true},
    {"BypassAllFX", Routing, true},

    {"bPositioningInfoOverrideParent", Positioning, false},
    {"bHasListenerRelativeRouting", Positioning, false},
    {"ePannerType", Positioning, false},
    {"e3DPositionType", Positioning, false},
    {"eSpatializationMode", Positioning, false},
    {"bEnableAttenuation", Positioning, false},
    {"AttenuationID", Positioning, true},
    {"CenterPCT", Positioning, true},
    {"PAN_LR", Positioning, true},
    {"PAN_FR", Positioning, true},
    {"PAN_UD", Positioning, true},
    {"PositioningTypeBlend", Positioning, true},
    {"bHoldEmitterPosAndOrient", Positioning, false},
    {"bHoldListenerOrient", Positioning, false},
    {"bEnableDiffraction", Positioning, false},

    {"bOverrideMidiEventsBehavior", Midi, false},
    {"bOverrideMidiNoteTracking", Midi, false},
    {"bEnableMidiNoteTracking", Midi, false},
    {"bIsMidiBreakLoopOnNoteOff", Midi, false},
    {"bOverrideParentMidiTarget", Midi, false},
    {"bOverrideParentMidiTempo", Midi, false},
    {"bMidiTargetTypeBus", Midi, false},

    {"bOverrideHdrEnvelope", Other, false},
    {"bOverrideAnalysis", Other, false},
    {"bNormalizeLoudness", Other, false},
    {"bEnableEnvelope", Other, false},
    {"bIsHdrBus", Other, false},
    {"bHdrReleaseModeExponential", Other, false},
    {"bIsBackgroundMusic", Other, false},
    {"RecoveryTime", Other, false},
    {"fMaxDuckVolume", Other, false},
});

ParamGroup group_by_prefix(std::string_view name) {
    if (name.starts_with("UserAuxSend")) {
        return Routing;
    }
    if (name.starts_with("Positioning_")) {
        return Positioning;
    }
    if (name.starts_with("Midi")) {
        return Midi;
    }
    return Other;
}

// A property of the object: its value and randomizer range.
struct BankValue {
    std::string name;
    const wwiser::Field* value = nullptr;
    const wwiser::Field* min = nullptr;
    const wwiser::Field* max = nullptr;
};

BankValue& value_named(std::vector<BankValue>& values, std::string name) {
    const auto found = std::ranges::find(values, name, &BankValue::name);
    if (found != values.end()) {
        return *found;
    }
    values.push_back({std::move(name)});
    return values.back();
}

// The items of the AkPropBundles of `params`; banks up to v56 keep
// "Volume", "Volume.min", "Volume.max" as fields of `params` instead.
std::vector<BankValue> bank_values(const wwiser::Node& params) {
    std::vector<BankValue> values;
    const auto& props = params.root().defs().prop_id();
    const bool bundles = std::ranges::any_of(params.children(), [](const auto& child) {
        return child->kind() == wwiser::NodeKind::Object && child->name().starts_with("AkPropBundle");
    });
    for (const auto& child : params.children()) {
        if (child->kind() == wwiser::NodeKind::Field) {
            if (bundles) {
                continue;  // the object's own fields, listed in kParams
            }
            std::string_view name = child->name();
            const auto* field = static_cast<const wwiser::Field*>(child.get());
            if (name.ends_with(".min") || name.ends_with(".max")) {
                auto& value = value_named(values, std::string(name.substr(0, name.size() - 4)));
                (name.ends_with(".min") ? value.min : value.max) = field;
            } else if (name != "cProps") {
                value_named(values, std::string(name)).value = field;
            }
            continue;
        }
        if (!child->name().starts_with("AkPropBundle")) {
            continue;
        }
        for (const NodeView& item : NodeView(child.get()).list("pProps").items()) {
            const wwiser::Field* id = item.field("pID");
            if (!id) {
                continue;
            }
            auto& value = value_named(values, lut_name(id, id->int_value(), props));
            if (const auto* single = item.field("pValue")) {
                value.value = single;
            }
            if (const auto* min = item.field("min")) {
                value.min = min;
            }
            if (const auto* max = item.field("max")) {
                value.max = max;
            }
        }
    }
    return values;
}

const wwiser::Object* params_node(const wwiser::Object& object) {
    if (const auto* params = wwiser::find_object(object, "NodeInitialParams")) {
        return params;
    }
    return wwiser::find_object(object, "BusInitialParams");
}

bool shown_without_value(Shown shown, const wwiser::Object& object) {
    switch (shown) {
        case Shown::InBank: return false;
        case Shown::Always: return true;
        case Shown::Nodes: return !wwiser::Hierarchy::is_bus(object);
        case Shown::Sounds: return object.name() == "CAkSound";
    }
    return false;
}

// The field of a row, or each of them numbered.
void add_fields(std::vector<ObjectParam>& params, const wwiser::Object& object, const ParamInfo& info) {
    std::vector<const wwiser::Field*> fields;
    if (info.repeated) {
        fields = wwiser::find_fields(object, info.name);
    } else if (const auto* field = wwiser::find_field(object, info.name)) {
        fields.push_back(field);
    }
    for (std::size_t i = 0; i < fields.size(); ++i) {
        ObjectParam param{info.group, std::string(info.name), false, fields[i]};
        param.ref = info.ref;
        param.nth = info.repeated ? static_cast<int>(i) + 1 : 0;
        params.push_back(std::move(param));
    }
}

}  // namespace

bool has_object_params(const wwiser::Object& object) {
    return params_node(object) != nullptr;
}

std::vector<ObjectParam> object_params(const wwiser::Object& object) {
    std::vector<ObjectParam> params;
    std::vector<BankValue> values;
    if (const auto* node = params_node(object)) {
        values = bank_values(*node);
    }
    for (const ParamInfo& info : kParams) {
        if (!info.property) {
            add_fields(params, object, info);
            continue;
        }
        const auto fallback = shown_without_value(info.shown, object) ? std::optional(info.fallback) : std::nullopt;
        const auto found = std::ranges::find(values, info.name, &BankValue::name);
        if (found != values.end()) {
            params.push_back({info.group, found->name, true, found->value, found->min, found->max, fallback});
            values.erase(found);
        } else if (fallback) {
            params.push_back({info.group, std::string(info.name), true, nullptr, nullptr, nullptr, fallback});
        }
    }
    for (auto& value : values) {
        params.push_back({group_by_prefix(value.name), std::move(value.name), true, value.value, value.min, value.max});
    }
    std::ranges::stable_sort(params, {}, &ObjectParam::group);
    return params;
}

}  // namespace wq
