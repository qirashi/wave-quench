#include "core/effects.h"

#include "core/edit_tools.h"

#include <wwiser/bank_edit.h>
#include <wwiser/hierarchy.h>
#include <wwiser/writer.h>

#include <algorithm>

namespace wq {
namespace {

NodeView first_object(const wwiser::Object& obj) {
    const std::vector<NodeView> objects = NodeView(&obj).items();
    return objects.empty() ? NodeView() : objects.front();
}

// The plugin's own object in FxBaseInitialValues (AkGainFXParams...): the
// one that is neither the RTPCs nor the states.
NodeView plugin_params(const NodeView& base) {
    for (const NodeView& item : base.items()) {
        const std::string_view name = item.node()->name();
        if (name != "InitialRTPC" && name != "StateChunk") {
            return item;
        }
    }
    return {};
}

wwiser::FieldType field_type(ParamEncoding encoding) noexcept {
    switch (encoding) {
        case ParamEncoding::F32: return wwiser::FieldType::F32;
        case ParamEncoding::I32: return wwiser::FieldType::S32;
        case ParamEncoding::U32: return wwiser::FieldType::U32;
        case ParamEncoding::U16: return wwiser::FieldType::U16;
        case ParamEncoding::U8:
        case ParamEncoding::Flag: return wwiser::FieldType::U8;
    }
    return wwiser::FieldType::U8;
}

// The values of a block kept as bytes, at their places in the table.
std::vector<PluginField> block_values(const std::vector<const PluginParam*>& params, const wwiser::Field& gap) {
    std::vector<PluginField> fields;
    std::size_t offset = 0;
    for (const PluginParam* param : params) {
        fields.push_back({param, &gap, BlockValue{offset, field_type(param->encoding), param->name}});
        offset += encoding_size(param->encoding);
    }
    return fields;
}

// The fields that hold bytes of the block, in the order of the bytes.
void block_fields(const wwiser::Node& node, std::vector<const wwiser::Field*>& out) {
    for (const auto& child : node.children()) {
        if (child->kind() == wwiser::NodeKind::Field) {
            const auto& field = static_cast<const wwiser::Field&>(*child);
            if (field.size() > 0) {
                out.push_back(&field);
            }
        } else {
            block_fields(*child, out);
        }
    }
}

}  // namespace

EffectChain read_effect_chain(const NodeView& fx_params) {
    EffectChain chain;
    chain.override_parent = fx_params.integer_or("bIsOverrideParentFX", 0) != 0;
    chain.bypass = fx_params.integer_or("bitsFXBypass", 0);
    chain.bypass_all = fx_params.integer_or("bBypassAll", (chain.bypass >> 4) & 1) != 0;
    for (const NodeView& item : fx_params.list("pFXChunk").items()) {
        EffectSlot slot;
        slot.index = item.integer_or("uFXIndex", 0);
        slot.fx_id = item.integer_or("fxID", 0);
        if (const auto bits = item.integer("bitVector")) {
            slot.bypassed = (*bits & 1) != 0;
            slot.shareset = (*bits & 2) != 0;
            slot.rendered = (*bits & 4) != 0;
        } else {
            slot.shareset = item.integer_or("bIsShareSet", 0) != 0;
            // Busses name the flag "_bIsRendered" (unused there), audio objects "bIsRendered".
            slot.rendered = item.integer_or("bIsRendered", item.integer_or("_bIsRendered", 0)) != 0;
        }
        chain.effects.push_back(slot);
    }
    return chain;
}

Effect read_effect(const wwiser::Object& fx) {
    Effect effect;
    effect.id = wwiser::Hierarchy::id(fx).value_or(0);
    effect.shareset = fx.name() == "CAkFxShareSet";
    effect.big_endian = fx.root().big_endian();
    effect.bank_version = fx.root().version();
    const NodeView base = first_object(fx);
    effect.fx_id = base.integer_or("fxID", 0);
    if (base.integer_or("uSize", 0) > 0) {
        if (const NodeView params = plugin_params(base)) {
            effect.params = wwiser::node_bytes(*params.node());
        }
    }
    for (const NodeView& item : base.list("media").items()) {
        effect.media.push_back(item.integer_or("sourceId", 0));
    }
    effect.rtpcs = read_rtpcs(base.object("InitialRTPC"));
    effect.states = read_state_chunk(base.object("StateChunk"));
    return effect;
}

wwiser::FieldValue PluginField::value() const {
    return block ? read_block_value(*field, *block) : field->value();
}

const PluginLayout* effect_layout(const wwiser::Object& object) {
    if (object.name() != "CAkFxShareSet" && object.name() != "CAkFxCustom") {
        return nullptr;
    }
    const NodeView base = first_object(object);
    const auto size = base.integer_or("uSize", 0);
    return plugin_layout(base.integer_or("fxID", 0), size > 0 ? static_cast<std::size_t>(size) : 0,
                         object.root().version());
}

PluginFields plugin_fields(const wwiser::Object& fx) {
    PluginFields result;
    result.plugin = effect_layout(fx);
    const NodeView base = result.plugin ? first_object(fx) : NodeView();
    const NodeView params = base.integer_or("uSize", 0) > 0 ? plugin_params(base) : NodeView();
    if (!result.plugin || result.plugin->source == LayoutSource::Unknown || !params) {
        return result;
    }
    std::vector<const wwiser::Field*> fields;
    block_fields(*params.node(), fields);
    std::ranges::sort(fields, {}, [](const wwiser::Field* field) { return field->offset(); });
    const auto table = block_params(*result.plugin, wwiser::node_bytes(*params.node()), fx.root().big_endian());
    if (table.empty()) {
        return result;
    }
    if (table.front()->byte_offset >= 0) {
        // Only expose individually addressable fields. A bit mask or a combined
        // mode/scope word must never be replaced by the value of one control.
        if (fields.empty()) {
            return result;
        }
        const auto start = fields.front()->offset();
        for (const auto* param : table) {
            if (param->bit >= 0) {
                continue;
            }
            const auto offset = start + static_cast<std::size_t>(param->byte_offset);
            const auto found = std::ranges::find_if(fields, [&](const auto* field) {
                return field->offset() == offset && field->size() == encoding_size(param->encoding) &&
                       field->type() != wwiser::FieldType::Gap;
            });
            if (found != fields.end()) {
                result.fields.push_back({param, *found, std::nullopt});
            }
        }
        return result;
    }
    if (fields.size() == 1 && fields.front()->type() == wwiser::FieldType::Gap) {
        result.fields = block_values(table, *fields.front());
        return result;
    }
    if (fields.size() < table.size()) {
        return result;
    }
    if (result.plugin->source != LayoutSource::Prefix) {
        std::size_t trailing_size = 0;
        for (std::size_t i = table.size(); i < fields.size(); ++i) {
            trailing_size += fields[i]->size();
        }
        if (trailing_size != result.plugin->trailer.size()) {
            return result;
        }
    }
    for (std::size_t i = 0; i < table.size(); ++i) {
        if (fields[i]->size() != encoding_size(table[i]->encoding)) {
            result.fields.clear();
            return result;
        }
        result.fields.push_back({table[i], fields[i], std::nullopt});
    }
    return result;
}

namespace {

std::unique_ptr<wwiser::Root> with_plugin_block(const wwiser::Object& fx, std::int64_t id,
                                                const std::vector<std::uint8_t>& original,
                                                const std::vector<std::uint8_t>& block) {
    if (block == original) {
        return nullptr;
    }

    auto work = wwiser::rebuild(fx.root());
    const auto* effect = wwiser::find_hirc_object(*work, id);
    if (!effect) {
        throw wwiser::Error("the effect is missing after parsing the bank");
    }
    const auto base = first_object(*effect);
    const auto params = plugin_params(base);
    const auto* size = base.field("uSize");
    if (!params || !size || read_effect(*effect).params != original) {
        throw wwiser::Error("the plugin parameter block changed after parsing the bank");
    }

    const std::size_t offset = size->offset() + size->size();
    work->remove_node(*const_cast<wwiser::Node*>(params.node()));
    work->insert_bytes(offset, *base.node(), block, "Plugin parameters");
    wwiser::FieldRef(*size).set_value(static_cast<std::int64_t>(block.size()));

    auto result = wwiser::rebuild(*work);
    check_parsed(fx.root(), *result);
    const auto* changed = wwiser::find_hirc_object(*result, id);
    if (!changed || read_effect(*changed).params != block) {
        throw wwiser::Error("the rebuilt plugin parameter block did not match");
    }
    return result;
}

}  // namespace

std::unique_ptr<wwiser::Root> with_matrix_reverb(const wwiser::Object& fx, std::string_view property,
                                                 std::int64_t value) {
    const auto* plugin = effect_layout(fx);
    const auto id = wwiser::Hierarchy::id(fx);
    if (!plugin || plugin->source != LayoutSource::MatrixReverb || !id || fx.root().big_endian()) {
        throw wwiser::Error("the object has no supported Matrix Reverb block");
    }
    const auto original = read_effect(fx).params;
    auto block = resize_matrix_reverb(*plugin, original, property, value);
    if (!block) {
        throw wwiser::Error("invalid Matrix Reverb parameters");
    }
    return with_plugin_block(fx, *id, original, *block);
}

std::unique_ptr<wwiser::Root> with_reflect_curve(const wwiser::Object& fx, std::uint16_t curve,
                                                 std::span<const ReflectPoint> points) {
    const auto id = wwiser::Hierarchy::id(fx);
    if (!id || !effect_layout(fx) || fx.root().version() > 141 || fx.root().big_endian()) {
        throw wwiser::Error("the object has no supported Reflect block");
    }
    const auto effect = read_effect(fx);
    if (effect.fx_id != kReflect) {
        throw wwiser::Error("the object is not a Reflect effect");
    }
    return with_plugin_block(fx, *id, effect.params, replace_reflect_curve(effect.params, curve, points));
}

}  // namespace wq
