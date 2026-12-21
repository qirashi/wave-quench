#include "core/object_params.h"

#include "core/bank_view.h"
#include "core/prop_edit.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <string_view>

namespace wq {
namespace {

using enum ParamGroup;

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
                continue;  // the object's own fields, listed in the table
            }
            std::string_view name = child->name();
            const auto* field = static_cast<const wwiser::Field*>(child);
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
        for (const NodeView& item : NodeView(child).list("pProps").items()) {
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

constexpr std::string_view kModulatorValues = "ModulatorInitialValues";
constexpr std::array<std::string_view, 3> kParamsNodes = {"NodeInitialParams", "BusInitialParams", kModulatorValues};

const wwiser::Object* params_node(const wwiser::Object& object) {
    for (const std::string_view name : kParamsNodes) {
        if (const auto* params = wwiser::find_object(object, name)) {
            return params;
        }
    }
    return nullptr;
}

bool shown_without_value(Shown shown, const wwiser::Object& object) {
    switch (shown) {
        case Shown::InBank: return false;
        case Shown::Always: return true;
        case Shown::Nodes: return !wwiser::Hierarchy::is_bus(object);
        case Shown::Sounds: return object.name() == "CAkSound";
        case Shown::Lfo: return object.name() == "CAkLFOModulator";
        case Shown::Envelope: return object.name() == "CAkEnvelopeModulator";
        case Shown::Time: return object.name() == "CAkTimeModulator";
    }
    return false;
}

// The field of a row, or each of them numbered.
void add_fields(std::vector<ObjectParam>& params, const wwiser::Object& object, const PropertyInfo& info) {
    std::vector<wwiser::FieldRef> fields;
    if (info.repeated) {
        fields = wwiser::find_values(object, info.name);
    } else if (const auto field = wwiser::find_value(object, info.name)) {
        fields.push_back(field);
    }
    for (std::size_t i = 0; i < fields.size(); ++i) {
        ObjectParam param{info.group, std::string(info.name), false, fields[i]};
        param.info = &info;
        param.nth = info.repeated ? static_cast<int>(i) + 1 : 0;
        params.push_back(std::move(param));
    }
}

}  // namespace

bool has_object_params(const wwiser::Object& object) {
    return params_node(object) != nullptr;
}

bool has_modulator_params(const wwiser::Object& object) {
    const auto* node = params_node(object);
    return node && node->name() == kModulatorValues;
}

namespace {

const wwiser::Object* params_bundle(const wwiser::Object& object, std::string_view name) {
    const auto* node = params_node(object);
    if (!node) {
        return nullptr;
    }
    for (const auto& child : node->children()) {
        if (child->kind() == wwiser::NodeKind::Object && child->name() == name) {
            return static_cast<const wwiser::Object*>(child);
        }
    }
    return nullptr;
}

}  // namespace

const wwiser::Object* value_bundle(const wwiser::Object& object) {
    return params_bundle(object, "AkPropBundle<AkPropValue,unsigned char>");
}

const wwiser::Object* range_bundle(const wwiser::Object& object) {
    return params_bundle(object, "AkPropBundle<RANGED_MODIFIERS<AkPropValue>>");
}

std::vector<ObjectParam> object_params(const wwiser::Object& object, std::string_view only) {
    only = older_property_name(only);
    std::vector<ObjectParam> params;
    std::vector<BankValue> values;
    const auto* node = params_node(object);
    if (node) {
        values = bank_values(*node);
    }
    if (node && object.root().version() <= 56 && object.name() == "CAkSound") {
        if (const auto* initial = wwiser::find_object(object, "SoundInitialValues")) {
            auto& loop = value_named(values, "Loop");
            const NodeView view(initial);
            loop.value = view.field("Loop");
            loop.min = view.field("LoopMod.min");
            loop.max = view.field("LoopMod.max");
        }
    }
    const bool modulator = has_modulator_params(object);
    const PropOwner owner = wwiser::Hierarchy::is_bus(object) ? PropOwner::Bus : PropOwner::Audio;
    for (const PropertyInfo& info : modulator ? modulator_property_table() : property_table()) {
        if (!only.empty() && info.name != only) {
            continue;
        }
        if (info.source == PropSource::Field) {
            add_fields(params, object, info);
            continue;
        }
        const auto fallback =
            shown_without_value(info.shown, object) ? std::optional(info.default_for(owner)) : std::nullopt;
        const auto found = std::ranges::find_if(
            values, [&info](const BankValue& value) { return older_property_name(value.name) == info.name; });
        if (found != values.end()) {
            params.push_back({info.group, found->name, true, found->value, found->min, found->max, fallback, &info});
            values.erase(found);
        } else if (fallback && value_bundle(object) && property_id(object, info.name)) {
            params.push_back({info.group, std::string(info.name), true, nullptr, nullptr, nullptr, fallback, &info});
        }
    }
    for (auto& value : values) {
        if (!only.empty() && older_property_name(value.name) != only) {
            continue;
        }
        params.push_back({group_by_prefix(value.name), std::move(value.name), true, value.value, value.min, value.max});
    }
    std::ranges::stable_sort(params, {}, &ObjectParam::group);
    return params;
}

const ValueSpec* sync_value_spec(std::string_view param, std::int64_t param_id, const PluginLayout* plugin) {
    if (plugin) {
        const PluginParam* found = param_by_rtpc_id(*plugin, param_id);
        return found ? &found->edit : nullptr;
    }
    const PropertyInfo* info = property_info(param);
    if (!info && param.starts_with("BypassFX")) {
        const auto suffix = param.substr(std::string_view("BypassFX").size());
        std::size_t slot = 0;
        const auto [end, error] = std::from_chars(suffix.data(), suffix.data() + suffix.size(), slot);
        if (error == std::errc{} && end == suffix.data() + suffix.size() && slot < 255) {
            info = property_info("BypassFX0");
        }
    }
    if (!info) {
        info = modulator_parameter_info(param);
    }
    return info ? &info->edit : nullptr;
}

}  // namespace wq
