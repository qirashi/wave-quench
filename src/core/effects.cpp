#include "core/effects.hpp"

#include <wwiser/hierarchy.hpp>
#include <wwiser/writer.hpp>

namespace wwtools {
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

}  // namespace

EffectChain read_effect_chain(const NodeView& fx_params) {
    EffectChain chain;
    chain.override_parent = fx_params.integer_or("bIsOverrideParentFX", 0) != 0;
    chain.bypass = fx_params.integer_or("bitsFXBypass", 0);
    for (const NodeView& item : fx_params.list("pFXChunk").items()) {
        // Busses name the flag "_bIsRendered" (unused there), audio objects "bIsRendered".
        const bool rendered = item.integer_or("bIsRendered", item.integer_or("_bIsRendered", 0)) != 0;
        chain.slots.push_back({item.integer_or("uFXIndex", 0), item.integer_or("fxID", 0),
                               item.integer_or("bIsShareSet", 0) != 0, rendered});
    }
    return chain;
}

Effect read_effect(const wwiser::Object& fx) {
    Effect effect;
    effect.id = wwiser::Hierarchy::id(fx).value_or(0);
    effect.shareset = fx.name() == "CAkFxShareSet";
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

}  // namespace wwtools
