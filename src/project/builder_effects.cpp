#include "core/ducking.hpp"
#include "core/plugin_layouts.hpp"
#include "project/project_builder.hpp"
#include "project/property_rules.hpp"

#include <wwiser/hierarchy.hpp>

#include <algorithm>
#include <format>

// Effects (ShareSets in the Effects work unit, custom effects inside the
// slot that uses them), ducking of busses and modulators.

namespace wwtools::project {
namespace {

NodeView initial_values(const wwiser::Object& obj) {
    const std::vector<NodeView> objects = NodeView(&obj).items();
    return objects.empty() ? NodeView() : objects.front();
}

PropType plugin_prop_type(ParamKind kind) noexcept {
    switch (kind) {
        case ParamKind::Bool: return PropType::Bool;
        case ParamKind::Int:
        case ParamKind::GameParameter: return PropType::Int32;
        case ParamKind::Real: return PropType::Real32;
    }
    return PropType::Real32;
}

// Name of a plugin for the notes.
std::string plugin_label(std::int64_t fx_id) {
    const PluginLayout* plugin = plugin_layout(fx_id);
    return plugin != nullptr ? std::string(plugin->name) : std::format("0x{:08X}", fx_id);
}

// Wwise leaves out the properties equal to their default.
bool is_default(const PluginValue& value) noexcept {
    const PluginParam& param = *value.param;
    if (param.kind == ParamKind::Bool) {
        return (value.value != 0) == (param.default_value != 0);
    }
    return static_cast<float>(value.value) == param.default_value;
}

const PluginLayout* effect_layout(std::int64_t fx_id) noexcept {
    const PluginLayout* plugin = plugin_layout(fx_id);
    return plugin != nullptr && plugin->id.type == kPluginEffect ? plugin : nullptr;
}

std::string_view modulator_type(ModulatorKind kind) noexcept {
    switch (kind) {
        case ModulatorKind::Lfo: return "ModulatorLfo";
        case ModulatorKind::Envelope: return "ModulatorEnvelope";
        case ModulatorKind::Time: return "ModulatorTime";
    }
    return "ModulatorLfo";
}

// AkCurveInterpolation -> FadeCurve of a DuckItem.
std::string_view fade_curve(CurveShape shape) noexcept {
    switch (shape) {
        case CurveShape::Log3: return "FadeLog3";
        case CurveShape::Sine: return "FadeLog2";
        case CurveShape::Log1: return "FadeLog1";
        case CurveShape::InvSCurve: return "FadeInvSCurve";
        case CurveShape::SCurve: return "FadeSCurve";
        case CurveShape::Exp1: return "FadeExp1";
        case CurveShape::SineRecip: return "FadeExp2";
        case CurveShape::Exp3: return "FadeExp3";
        case CurveShape::Linear:
        case CurveShape::Constant: break;
    }
    return "FadeLinear";
}

constexpr std::int64_t kBusVolume = 5;  // AkPropID

bool exportable(const Effect& effect) {
    const PluginLayout* plugin = effect_layout(effect.fx_id);
    return plugin != nullptr && decode_params(*plugin, effect.params).has_value();
}

}  // namespace

// ------------------------------------------------------------------ collect

void ProjectBuilder::collect_effect(const wwiser::Object& fx) {
    Effect effect = read_effect(fx);
    const NodeView base = initial_values(fx);
    collect_rtpcs(base.object("InitialRTPC"));
    collect_state_chunk(base.object("StateChunk"));
    // The Meter writes a game parameter: it must exist in the project.
    if (const PluginLayout* plugin = plugin_layout(effect.fx_id)) {
        for (const PluginValue& value : decode_params(*plugin, effect.params).value_or(std::vector<PluginValue>{})) {
            if (value.param->kind == ParamKind::GameParameter && value.value != 0) {
                game_param(static_cast<std::int64_t>(value.value));
            }
        }
    }
    if (effect.shareset) {
        sharesets_.push_back(effect.id);
    }
    effects_.emplace(effect.id, std::move(effect));
}

// ------------------------------------------------------------------ identities

void ProjectBuilder::assign_effect_identities() {
    // ShareSets: Wwise drops their ShortID, the id is the hash of the name.
    const Guid effects_unit = work_unit_id(kEffects, kDefaultWorkUnit);
    NameScope effect_scope;
    for (const std::int64_t id : sharesets_) {
        if (exportable(effects_.at(id))) {
            effect_ids_[id] = {effect_scope.take(hashed_name(id), id), Guid::from_key(std::format("effect:{}", id)),
                               effects_unit};
        }
    }
    // Modulators keep their ShortID.
    const Guid modulators_unit = work_unit_id(kModulators, kDefaultWorkUnit);
    NameScope modulator_scope;
    for (const Modulator& modulator : modulators_) {
        modulator_ids_[modulator.id] = {modulator_scope.take(object_name(modulator.id), modulator.id),
                                        Guid::from_key(std::format("modulator:{}", modulator.id)), modulators_unit};
    }
}

std::optional<ObjectRef> ProjectBuilder::effect_ref(std::int64_t id) const {
    const auto it = effect_ids_.find(id);
    return it == effect_ids_.end() ? std::nullopt : std::optional(it->second.ref());
}

std::optional<ObjectRef> ProjectBuilder::modulator_ref(std::int64_t id) const {
    const auto it = modulator_ids_.find(id);
    return it == modulator_ids_.end() ? std::nullopt : std::optional(it->second.ref());
}

// ------------------------------------------------------------------ effects

void ProjectBuilder::build_effects() {
    WorkUnit& unit = work_unit(kEffects, std::string(kDefaultWorkUnit));
    for (const std::int64_t id : sharesets_) {
        if (effect_ids_.contains(id)) {
            if (std::optional<WwiseObject> effect = effect_object(id)) {
                unit.objects.push_back(std::move(*effect));
            }
        }
    }
}

std::optional<WwiseObject> ProjectBuilder::effect_object(std::int64_t id) {
    const auto it = effects_.find(id);
    if (it == effects_.end()) {
        note("Эффекты, которых нет в открытых банках, не перенесены (слотов)");
        return std::nullopt;
    }
    const Effect& effect = it->second;
    const PluginLayout* plugin = effect_layout(effect.fx_id);
    const auto values = plugin ? decode_params(*plugin, effect.params) : std::nullopt;
    if (!values) {
        note(std::format("Эффекты плагина {} не перенесены: параметры плагина неизвестны (слотов)",
                         plugin_label(effect.fx_id)));
        return std::nullopt;
    }

    std::string name = std::format("{} (Custom)", plugin->name);
    Guid guid = Guid::from_key(std::format("effect:{}", id));
    std::optional<std::uint32_t> short_id = static_cast<std::uint32_t>(id);
    if (effect.shareset) {
        const Identity& identity = effect_ids_.at(id);
        name = identity.name;
        guid = identity.id;
        short_id.reset();
    } else if (!written_customs_.insert(id).second) {
        // A custom effect belongs to one object: other users get a copy.
        guid = Guid::from_key(std::format("effect:{}:{}", id, report_.effects));
        short_id.reset();
        note("Собственный эффект на нескольких объектах: у копий новый ID (эффектов)");
    }
    WwiseObject out("Effect", std::move(name), guid, short_id);
    out.attr("PluginName", std::string(plugin->name));
    out.attr("CompanyID", std::to_string(plugin->id.company));
    out.attr("PluginID", std::to_string(plugin->id.number));
    out.attr("PluginType", std::to_string(kPluginEffect));
    apply_plugin_values(effect, *plugin, *values, out);  // StateInfo comes before PluginData
    if (!effect.media.empty()) {
        note(std::format("Импульсный отклик эффекта {} не перенесён: в банке он уже обработан Wwise, "
                         "WAV из него не восстановить — укажите файл в Wwise (эффектов)",
                         plugin->name));
    }

    std::optional<std::int64_t> output_param;
    for (const PluginValue& value : *values) {
        if (value.param->kind == ParamKind::GameParameter && value.value != 0) {
            output_param = static_cast<std::int64_t>(value.value);
        }
    }
    if (output_param) {
        if (const std::optional<ObjectRef> param = game_param_ref(*output_param)) {
            out.section("PluginData").add(object_ref({param->name, param->id, std::nullopt}, "GameParameter"));
        } else {
            note("Игровой параметр вывода Meter не найден (эффектов)");
        }
    }
    ++report_.effects;
    return out;
}

void ProjectBuilder::apply_plugin_values(const Effect& effect, const PluginLayout& plugin,
                                         const std::vector<PluginValue>& values, WwiseObject& out) {
    for (const PluginValue& value : values) {
        const PluginParam& param = *value.param;
        if (param.kind != ParamKind::GameParameter && !is_default(value)) {
            const PropType type = plugin_prop_type(param.kind);
            out.set(std::string(param.name), type, typed_value(type, value.value));
        }
    }
    // RTPCs and states name the plugin's properties by their own ids.
    const PropertyResolver resolve = [&plugin](std::int64_t rtpc_id, std::string_view) {
        const PluginParam* param = param_by_rtpc_id(plugin, rtpc_id);
        return param ? std::optional(ParameterProperty{std::string(param->name), plugin_prop_type(param->kind),
                                                       false, false})
                     : std::nullopt;
    };
    apply_rtpcs(effect.rtpcs, out, resolve);
    apply_states(effect.states, out, resolve);
}

void ProjectBuilder::apply_effects(const NodeView& fx_params, WwiseObject& out, bool audio) {
    const EffectChain chain = read_effect_chain(fx_params);
    for (const EffectSlot& slot : chain.slots) {
        const std::string reference = std::format("Effect{}", slot.index);
        if (slot.shareset) {
            if (const std::optional<ObjectRef> ref = effect_ref(slot.fx_id)) {
                out.reference(reference, *ref);
            } else {
                effect_object(slot.fx_id);  // notes why it is missing
            }
        } else if (const std::optional<WwiseObject> custom = effect_object(slot.fx_id)) {
            out.custom_reference(reference, *custom);
        }
        if (audio && slot.rendered) {
            out.set(std::format("RenderEffect{}", slot.index), PropType::Bool, true, true);
        }
    }
    for (std::int64_t index = 0; index < 4; ++index) {
        if (chain.bypassed(index)) {
            out.set(std::format("BypassEffect{}", index), PropType::Bool, true, true);
        }
    }
    if (chain.bypass_all()) {
        out.set("BypassEffect", PropType::Bool, true, true);
    }
}

// ------------------------------------------------------------------ ducking

// <DuckingList> of a bus: the busses it turns down while it plays.
void ProjectBuilder::apply_ducks(const NodeView& bus_initial, WwiseObject& out) {
    XmlElement list("DuckingList");
    for (const Duck& duck : read_ducks(bus_initial)) {
        const std::optional<ObjectRef> bus = bus_ref(duck.bus_id);
        if (!bus) {
            note("Приглушение шин, которых нет в открытых банках, не перенесено");
            continue;
        }
        XmlElement& item = list.add("DuckItem");
        item.add(object_ref(*bus, "BusRef"));
        XmlElement& param = item.add("DuckingParam");
        param.add("Volume").text(real_text(duck.volume));
        param.add("FadeInTime").text(real_text(duck.fade_in_ms / 1000.0));
        param.add("FadeOutTime").text(real_text(duck.fade_out_ms / 1000.0));
        param.add("FadeCurve").text(std::string(fade_curve(duck.curve)));
        if (duck.target == kBusVolume) {
            param.add("TargetProp").text("BusVolume");
        }
        ++report_.ducks;
    }
    if (list.has_children()) {
        out.section("DuckingList") = std::move(list);
    }
}

// ------------------------------------------------------------------ modulators

void ProjectBuilder::build_modulators() {
    WorkUnit& unit = work_unit(kModulators, std::string(kDefaultWorkUnit));
    for (const Modulator& modulator : modulators_) {
        const Identity& identity = modulator_ids_.at(modulator.id);
        WwiseObject out(std::string(modulator_type(modulator.kind)), identity.name, identity.id,
                        static_cast<std::uint32_t>(modulator.id));
        const auto has = [&](std::string_view name) {
            return std::ranges::any_of(modulator.props, [&](const BankProp& prop) { return prop.name == name; });
        };
        // The bank leaves out the engine's defaults, the project has others:
        // a scope of 0 (voice) where Wwise defaults to 1...
        if (!has("Scope")) {
            out.set("ModulatorScope", PropType::Int32, std::int64_t{0});
        }
        // ...and a duration of 10 s (the RTPC curves end there) where it defaults to 1 s.
        if (modulator.kind == ModulatorKind::Time && !has("Time_Duration")) {
            out.set("TimeModDuration", PropType::Real64, 10.0);
        }
        for (const BankProp& prop : modulator.props) {
            if (const std::optional<ModulatorProperty> target = modulator_property(prop.name)) {
                out.set(target->name, target->type, typed_value(target->type, prop.value));
            } else {
                note(std::format("Свойство модулятора {} не перенесено", prop.name));
            }
        }
        for (const BankRange& range : modulator.ranges) {
            const std::optional<ModulatorProperty> target = modulator_property(range.name);
            if (!target) {
                note(std::format("Случайное отклонение (Randomizer) свойства модулятора {} не перенесено", range.name));
                continue;
            }
            const Modifier modifier{Guid::from_key(std::format("modifier:{}:{}", identity.id.text(), target->name)),
                                    range.min, range.max};
            out.set_modifier(target->name, target->type, typed_value(target->type, target->default_value), false,
                             modifier);
        }
        apply_rtpcs(modulator.rtpcs, out, object_parameter);
        unit.objects.push_back(std::move(out));
        ++report_.modulators;
    }
}

}  // namespace wwtools::project
