#include "audio/convolution_ir.h"
#include "core/ducking.h"
#include "core/node_text.h"
#include "core/plugin_layouts.h"
#include "core/strings.h"
#include "project/curves.h"
#include "project/project_builder.h"
#include "project/property_rules.h"

#include <wwiser/defs.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>

// Effects (ShareSets in the Effects work unit, custom effects inside the
// slot that uses them), ducking of busses and modulators.

namespace wq::project {
namespace {

PropType plugin_prop_type(ParamKind kind) noexcept {
    switch (kind) {
        case ParamKind::Bool: return PropType::Bool;
        case ParamKind::Int:
        case ParamKind::GameParameter: return PropType::Int32;
        case ParamKind::Real: return PropType::Real32;
    }
    return PropType::Real32;
}

// The authoring tool leaves out the properties equal to their default.
bool is_default(const PluginValue& value) noexcept {
    const PluginParam& param = *value.param;
    if (param.kind == ParamKind::Bool) {
        return (value.value != 0) == (param.default_value != 0);
    }
    return static_cast<float>(value.value) == param.default_value;
}

const PluginLayout* effect_layout(const Effect& effect) noexcept {
    const PluginLayout* plugin = plugin_layout(effect.fx_id, effect.params.size());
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

// Reflect's fixed properties are followed by its own binary curve table.
// Each v135 curve has a 6-byte header and 12-byte points
// (X, transformed Y, interpolation). Only export whole,
// validated curve tables: a truncated or unfamiliar one must not silently
// turn into the Wwise factory curves.
constexpr std::int64_t kReflect = 0x00AB0003;
constexpr std::string_view kReflectCurveNames[] = {
    "Diffraction Attenuation",
    "Diffraction HPF",
    "Diffraction LPF",
    "Distance Attenuation (Emitter vs. Listener)",
    "Distance Attenuation (Image Source vs. Listener)",
    "Distance High-pass Filter (Image Source vs. Listener)",
    "Distance Low-pass Filter (Image Source vs. Listener)",
    "Distance Spread (Image Source vs. Listener)",
};

std::uint32_t reflect_word(std::span<const std::uint8_t> bytes, std::size_t offset) {
    std::uint32_t word = 0;
    for (unsigned index = 0; index != 4; ++index) {
        word |= static_cast<std::uint32_t>(bytes[offset + index]) << (8 * index);
    }
    return word;
}

struct ReflectCurve {
    std::size_t name_index = 0;
    std::int64_t flags = 0;
    Curve curve;
};

// Curve IDs are defined by the Reflect plugin and differ from its visual order.
constexpr std::size_t kReflectNameById[] = {4, 3, 7, 6, 5, 0, 2, 1};
constexpr CurveScaling kReflectScalingById[] = {
    CurveScaling::DB,  CurveScaling::DB, CurveScaling::None, CurveScaling::Log,
    CurveScaling::Log, CurveScaling::DB, CurveScaling::Log,  CurveScaling::Log,
};

// Prefer a simple authored value when it encodes to the exact float that the
// bank stores. Inverting the dB/log conversion alone may print -2.9999995
// for an authored -3 dB, whose re-encoding differs by one float ULP.
double reflect_project_y(float stored, CurveScaling scaling) {
    double y = stored;
    if (scaling == CurveScaling::DB) {
        y = stored == -1 ? -200 : stored < 0 ? 20 * std::log10(1 + stored) : -20 * std::log10(1 - stored);
    } else if (scaling == CurveScaling::Log) {
        y = std::pow(10, stored);
    }
    if (!std::isfinite(y)) {
        return y;
    }
    const auto encodes = [scaling, stored](double candidate) {
        double result = candidate;
        if (scaling == CurveScaling::DB) {
            result = candidate >= 0 ? 1 - std::pow(10, -candidate / 20) : std::pow(10, candidate / 20) - 1;
        } else if (scaling == CurveScaling::Log) {
            result = std::log10(candidate);
        }
        return static_cast<float>(result) == stored;
    };
    double factor = 1;
    for (int decimals = 0; decimals <= 7; ++decimals, factor *= 10) {
        const double rounded = std::round(y * factor) / factor;
        if (std::abs(rounded - y) <= std::max(1e-5, std::abs(y) * 1e-6) && encodes(rounded)) {
            return rounded;
        }
    }
    return y;
}

std::optional<std::vector<ReflectCurve>> reflect_curves(std::span<const std::uint8_t> block) {
    constexpr std::size_t kPrefix = 56;
    if (block.size() < kPrefix + 2) {
        return std::nullopt;
    }
    const auto u16 = [&block](std::size_t at) -> std::uint16_t {
        return static_cast<std::uint16_t>(block[at]) | (static_cast<std::uint16_t>(block[at + 1]) << 8);
    };
    std::size_t at = kPrefix;
    if (at + 2 > block.size()) {
        return std::nullopt;
    }
    const auto count = u16(at);
    at += 2;
    if (count != std::size(kReflectCurveNames)) {
        return std::nullopt;
    }
    std::vector<ReflectCurve> curves;
    std::uint32_t found_ids = 0;
    for (unsigned c = 0; c < count; ++c) {
        if (at + 6 > block.size()) {
            return std::nullopt;
        }
        const auto id = u16(at);
        const auto reserved = u16(at + 2);
        const auto points = u16(at + 4);
        at += 6;
        if (id >= std::size(kReflectCurveNames) || reserved != 0 || (found_ids & (1u << id)) != 0 || points < 2 ||
            points > 4096 || points > (block.size() - at) / 12) {
            return std::nullopt;
        }
        found_ids |= 1u << id;
        ReflectCurve curve;
        curve.name_index = kReflectNameById[id];
        curve.curve.scaling = kReflectScalingById[id];
        curve.flags = curve_flags(curve.curve.scaling, false);
        for (std::uint32_t p = 0; p < points; ++p) {
            const auto x = std::bit_cast<float>(reflect_word(block, at));
            const auto y = std::bit_cast<float>(reflect_word(block, at + 4));
            const auto shape = reflect_word(block, at + 8);
            at += 12;
            if (!std::isfinite(x) || !std::isfinite(y) || shape > 9) {
                return std::nullopt;
            }
            const double project_y = reflect_project_y(y, curve.curve.scaling);
            if (!std::isfinite(project_y)) {
                return std::nullopt;
            }
            curve.curve.points.push_back({x, project_y, static_cast<CurveShape>(shape)});
        }
        curves.push_back(std::move(curve));
    }
    return at == block.size() ? std::optional(std::move(curves)) : std::nullopt;
}

bool exportable(const Effect& effect) {
    const PluginLayout* plugin = effect_layout(effect);
    return plugin != nullptr && decode_params(*plugin, effect.params).has_value() &&
           (effect.fx_id != kReflect || reflect_curves(effect.params).has_value());
}

}  // namespace

std::string ProjectBuilder::plugin_label(std::int64_t id) const {
    if (const auto label = reported_plugin_label(workspace_.names(), id); !label.empty()) {
        return label;
    }
    const PluginLayout* plugin = plugin_layout(id);
    return plugin ? std::string(plugin->name) : std::format("0x{:08X}", id);
}

// ------------------------------------------------------------------ collect

void ProjectBuilder::collect_effect(const wwiser::Object& fx) {
    Effect effect = read_effect(fx);
    const NodeView base = initial_values(fx);
    collect_rtpcs(base.object("InitialRTPC"));
    collect_state_chunk(base.object("StateChunk"));
    // The Meter writes a game parameter: it must exist in the project.
    if (const PluginLayout* plugin = effect_layout(effect)) {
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
    // ShareSets: the authoring tool drops their ShortID, the id is the hash of the name.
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
            if (std::optional<ProjectObject> effect = effect_object(id)) {
                add_report_object(unit, id, std::move(*effect));
            }
        }
    }
}

std::optional<ProjectObject> ProjectBuilder::effect_object(std::int64_t id) {
    const auto it = effects_.find(id);
    if (it == effects_.end()) {
        note(Text::ExportEffectsMissing);
        return std::nullopt;
    }
    const Effect& effect = it->second;
    const PluginLayout* plugin = effect_layout(effect);
    const auto values = plugin ? decode_params(*plugin, effect.params) : std::nullopt;
    const auto reflect = effect.fx_id == kReflect ? reflect_curves(effect.params) : std::nullopt;
    if (!values || (effect.fx_id == kReflect && !reflect)) {
        note(Text::ExportPluginEffectsUnknown, plugin_label(effect.fx_id));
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
        note(Text::ExportCustomEffectShared);
    }
    ProjectObject out("Effect", std::move(name), guid, short_id);
    out.attr("PluginName", std::string(plugin->name));
    out.attr("CompanyID", std::to_string(plugin->id.company));
    out.attr("PluginID", std::to_string(plugin->id.number));
    out.attr("PluginType", std::to_string(kPluginEffect));
    apply_plugin_values(effect, *plugin, *values, out);  // StateInfo comes before PluginData
    if (reflect) {
        XmlElement& list = out.section("PluginData").add("ReflectData").add("CurveList");
        list.attr("Version", "4");
        for (std::size_t i = 0; i < reflect->size(); ++i) {
            const ReflectCurve& entry = (*reflect)[i];
            const Guid curve_id = Guid::from_key(std::format("reflect:{}:{}", id, entry.name_index));
            list.add("CurveInfo")
                .attr("Name", std::string(kReflectCurveNames[entry.name_index]))
                .add(curve_xml(entry.curve, "", entry.flags, curve_id));
        }
    }
    if (!effect.media.empty() && (effect.fx_id != kConvolutionReverb || !add_convolution_source(effect, out))) {
        note(Text::ExportImpulseNotCarried, plugin->name);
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
            note(Text::ExportMeterParameterNotFound);
        }
    }
    ++report_.effects;
    return out;
}

bool ProjectBuilder::add_convolution_source(const Effect& effect, ProjectObject& out) {
    if (effect.media.size() != 1 || effect.media.front() == 0) {
        return false;
    }
    const auto media_id = effect.media.front();
    auto locations = workspace_.locate_media(media_id);
    const auto* object = workspace_.hierarchy().object(effect.id);
    if (object != nullptr) {
        const auto owner = std::ranges::find_if(locations, [&](const MediaLocation& copy) {
            return copy.file.kind == FileKind::Bank && workspace_.banks()[copy.file.index].root.get() == &object->root();
        });
        if (owner != locations.end()) {
            std::rotate(locations.begin(), owner, std::next(owner));
        }
    }

    for (const MediaLocation& copy : locations) {
        if (copy.prefetch) {
            continue;
        }
        std::vector<std::uint8_t> bytes;
        try {
            bytes = workspace_.media_bytes(copy);
        } catch (const std::runtime_error&) {
            continue;
        }
        if (bytes.empty()) {
            continue;
        }
        const auto fingerprint = Guid::from_key({reinterpret_cast<const char*>(bytes.data()), bytes.size()}).text();
        const auto name = std::format("{}-{}", media_id, fingerprint.substr(1, fingerprint.size() - 2));
        const auto filename = name + ".wav";
        const auto relative = std::filesystem::path("Plugins") / "Wwise Convolution Reverb" / "Wave Quench" / filename;
        auto job = std::ranges::find(model_.audio, relative, &AudioFileJob::relative);
        if (job == model_.audio.end()) {
            auto response = audio::decode_convolution_ir(bytes);
            if (!response) {
                continue;
            }
            model_.audio.push_back({media_id, relative, std::nullopt, std::move(response)});
            job = std::prev(model_.audio.end());
        }

        // The bank has already applied the author's optimization and volume curve.
        // An explicit stop also prevents Wwise from trimming the recovered tail.
        out.set("IRConvolutionThreshold", PropType::Real32, -144.0);
        out.set("IRLevelAutomate", PropType::Bool, false);
        const auto& response = *job->recovered;
        const auto channels = static_cast<std::int64_t>(response.channels);
        if (response.ambisonic) {
            // The low 32 bits store AkChannelConfig, the high 32 bits select FuMa.
            out.set("ChannelConfigOverride", PropType::Int64, (std::int64_t{2} << 32) | 0x200 | channels);
        } else if (response.channel_mask) {
            const auto mask = static_cast<std::int64_t>(*response.channel_mask);
            out.set("ChannelConfigOverride", PropType::Int64, (mask << 12) | (mask ? 0x100 : 0) | channels);
        }
        if (response.convolution) {
            const auto [size, type] = *response.convolution;
            if (options_.version == ProjectVersion::Wwise2019_2) {
                if (size >= 128 && size <= 4096) {
                    out.set("SoundEngineBlockSizeDefault", PropType::Int32, std::int64_t{size});
                }
            } else {
                if (size == 256 || size == 512 || size == 1024 || size == 2048) {
                    out.set("SoundEngineBlockSize", PropType::Int32, std::int64_t{size});
                }
                if (type == 0) {
                    out.set("FullPrecisionMedia", PropType::Bool, true);
                }
            }
        }
        if (response.sample_rate >= 24000 && response.sample_rate <= 48000 && response.sample_rate != 48000) {
            out.set("SoundEngineSampleRateDefault", PropType::Int32, std::int64_t{response.sample_rate});
        }
        out.set("IRConvolutionStop", PropType::Real64, static_cast<double>(response.frames()) / response.sample_rate);
        auto& source = out.inner("ChildrenList").add("PluginMediaSource");
        source.attr("Name", name).attr("ID", Guid::from_key(std::format("ir:{}:{}", out.id().text(), name)).text());
        source.add("ParentPluginID").text(std::to_string(kConvolutionReverb));
        source.add("PropertyList").add(property_xml({"DataFileName", PropType::String, "Wave Quench\\" + filename}));
        source.add("MediaIDList").add("MediaID").attr("ID", std::to_string(media_id));
        if (copy.file.kind == FileKind::Bank) {
            const auto bank = lowercase(workspace_.banks()[copy.file.index].root->bank_name());
            if (bank != "init") {
                convolution_banks_[effect.id] = bank;
            }
        }
        return true;
    }
    return false;
}

void ProjectBuilder::apply_plugin_values(const Effect& effect, const PluginLayout& plugin,
                                         const std::vector<PluginValue>& values, ProjectObject& out) {
    const bool modern = options_.version == ProjectVersion::Wwise2023_1;
    for (const PluginValue& value : values) {
        const PluginParam& param = *value.param;
        if (param.kind != ParamKind::GameParameter && (modern || !param.modern_only) && !is_default(value)) {
            const PropType type = plugin_prop_type(param.kind);
            out.set(std::string(param.name), type, typed_value(type, value.value));
        }
    }
    // RTPCs and states name the plugin's properties by their own ids.
    const PropertyResolver resolve = [&plugin, modern](std::int64_t rtpc_id, std::string_view) {
        const PluginParam* param = param_by_rtpc_id(plugin, rtpc_id);
        return param && (modern || !param->modern_only)
                   ? std::optional(
                         ParameterProperty{std::string(param->name), plugin_prop_type(param->kind), false, false})
                   : std::nullopt;
    };
    apply_rtpcs(effect.rtpcs, out, resolve);
    apply_states(effect.states, out, resolve);
}

void ProjectBuilder::apply_effects(const NodeView& fx_params, ProjectObject& out, const Identity* bus) {
    const EffectChain chain = read_effect_chain(fx_params);
    const bool modern = options_.version == ProjectVersion::Wwise2023_1;
    for (const EffectSlot& slot : chain.effects) {
        if (!modern && slot.index >= 4) {
            continue;
        }
        const std::string reference = std::format("Effect{}", slot.index);
        if (slot.shareset) {
            if (const std::optional<ObjectRef> ref = effect_ref(slot.fx_id)) {
                out.reference(reference, *ref);
            } else {
                effect_object(slot.fx_id);  // notes why it is missing
            }
        } else if (const std::optional<ProjectObject> custom = effect_object(slot.fx_id)) {
            out.custom_reference(reference, *custom);
        }
        if (bus != nullptr) {
            if (const auto bank = convolution_banks_.find(slot.fx_id); bank != convolution_banks_.end()) {
                auto& inclusions = convolution_bus_inclusions_[bank->second];
                if (std::ranges::find(inclusions, bus->id, &ObjectRef::id) == inclusions.end()) {
                    inclusions.push_back(bus->ref());
                }
            }
        } else if (slot.rendered) {
            out.set(std::format("RenderEffect{}", slot.index), PropType::Bool, true, true);
        }
        if (slot.bypassed) {
            out.set(std::format("BypassEffect{}", slot.index), PropType::Bool, true, true);
        }
    }
    for (std::int64_t index = 0; index < 4; ++index) {
        if (chain.bypassed(index)) {
            out.set(std::format("BypassEffect{}", index), PropType::Bool, true, true);
        }
    }
    if (chain.bypass_all) {
        out.set("BypassEffect", PropType::Bool, true, true);
    }
}

// ------------------------------------------------------------------ ducking

// <DuckingList> of a bus: the busses it turns down while it plays.
void ProjectBuilder::apply_ducks(const NodeView& bus_initial, ProjectObject& out) {
    XmlElement list("DuckingList");
    for (const Duck& duck : read_ducks(bus_initial)) {
        const std::optional<ObjectRef> bus = bus_ref(duck.bus_id);
        if (!bus) {
            note(Text::ExportDuckingMissingBusses);
            continue;
        }
        XmlElement& item = list.add("DuckItem");
        item.add(object_ref(*bus, "BusRef"));
        XmlElement& param = item.add("DuckingParam");
        param.add("Volume").text(real_text(duck.volume));
        param.add("FadeInTime").text(real_text(duck.fade_in_ms / 1000.0));
        param.add("FadeOutTime").text(real_text(duck.fade_out_ms / 1000.0));
        param.add("FadeCurve").text(std::string(fade_curve(duck.curve)));
        if (bus_initial.node()->root().defs().prop_id().find(duck.target) == "BusVolume") {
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
        ProjectObject out(std::string(modulator_type(modulator.kind)), identity.name, identity.id,
                        static_cast<std::uint32_t>(modulator.id));
        const auto has = [&](std::string_view name) {
            return std::ranges::any_of(modulator.props, [&](const BankProp& prop) { return prop.name == name; });
        };
        // The bank leaves out the engine's defaults, the project has others:
        // a scope of 0 (voice) where the project defaults to 1...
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
                note(Text::ExportModulatorPropertyNotCarried, prop.name);
            }
        }
        for (const BankRange& range : modulator.ranges) {
            const std::optional<ModulatorProperty> target = modulator_property(range.name);
            if (!target) {
                note(Text::ExportModulatorRandomizerNotCarried, range.name);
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

}  // namespace wq::project
