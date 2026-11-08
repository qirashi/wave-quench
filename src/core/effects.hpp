#pragma once

#include "core/bank_view.hpp"
#include "core/rtpc.hpp"
#include "core/states.hpp"

#include <wwiser/node.hpp>

#include <cstdint>
#include <vector>

// Effects of a bank: the effect slots of an audio object or a bus, and the
// effect objects (CAkFxShareSet, CAkFxCustom) with the parameter block of
// their plugin. Read once for the project export, and later for editing
// effects and for playback.

namespace wwtools {

struct EffectSlot {
    std::int64_t index = 0;  // 0..3
    std::int64_t fx_id = 0;  // the CAkFxShareSet or CAkFxCustom
    bool shareset = false;
    bool rendered = false;
};

// "NodeInitialFxParams" of an audio object or "BusInitialFxParams" of a bus.
struct EffectChain {
    bool override_parent = false;  // audio objects only
    std::int64_t bypass = 0;       // bitsFXBypass: bits 0..3 per slot, bit 4 all
    std::vector<EffectSlot> slots;

    bool bypassed(std::int64_t index) const noexcept { return ((bypass >> index) & 1) != 0; }
    bool bypass_all() const noexcept { return ((bypass >> 4) & 1) != 0; }
};

EffectChain read_effect_chain(const NodeView& fx_params);

struct Effect {
    std::int64_t id = 0;
    std::int64_t fx_id = 0;  // plugin id
    bool shareset = false;
    std::vector<std::uint8_t> params;  // the plugin's parameter block
    std::vector<std::int64_t> media;   // .wem the plugin uses (impulse responses)
    std::vector<Rtpc> rtpcs;            // on plugin properties: param_id is their rtpc_id
    StateChunk states;                  // property ids are rtpc_ids too
};

// A CAkFxShareSet or CAkFxCustom object.
Effect read_effect(const wwiser::Object& fx);

}  // namespace wwtools
