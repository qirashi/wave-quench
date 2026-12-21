#pragma once

#include "core/bank_view.h"
#include "core/block_value.h"
#include "core/plugin_layouts.h"
#include "core/reflect.h"
#include "core/rtpc.h"
#include "core/states.h"

#include <wwiser/node.h>

#include <cstdint>
#include <optional>
#include <vector>

// Effects of a bank: the effect slots of an audio object or a bus, and the
// effect objects (CAkFxShareSet, CAkFxCustom) with the parameter block of
// their plugin. Read once for the project export, and later for editing
// effects and for playback.

namespace wq {

inline constexpr std::int64_t kConvolutionReverb = 0x007F0003;

struct EffectSlot {
    std::int64_t index = 0;
    std::int64_t fx_id = 0;  // the CAkFxShareSet or CAkFxCustom
    bool shareset = false;
    bool rendered = false;
    bool bypassed = false;
};

// "NodeInitialFxParams" of an audio object or "BusInitialFxParams" of a bus.
struct EffectChain {
    bool override_parent = false;  // audio objects only
    std::int64_t bypass = 0;       // bitsFXBypass: bits 0..3 per slot, bit 4 all
    bool bypass_all = false;
    std::vector<EffectSlot> effects;  // not "slots": a word of Qt

    bool bypassed(std::int64_t index) const noexcept { return ((bypass >> index) & 1) != 0; }
};

EffectChain read_effect_chain(const NodeView& fx_params);

struct Effect {
    std::int64_t id = 0;
    std::int64_t fx_id = 0;  // plugin id
    bool shareset = false;
    bool big_endian = false;
    std::uint32_t bank_version = 0;
    std::vector<std::uint8_t> params;  // the plugin's parameter block
    std::vector<std::int64_t> media;   // .wem the plugin uses (impulse responses)
    std::vector<Rtpc> rtpcs;            // on plugin properties: param_id is their rtpc_id
    StateChunk states;                  // property ids are rtpc_ids too
};

// A CAkFxShareSet or CAkFxCustom object.
Effect read_effect(const wwiser::Object& fx);

// The fields of the parameter block of an effect object, each with its
// parameter of the plugin table: the block's values are edited as fields.
// A block the bank tree keeps as bytes (one gap field) is edited in them.
struct PluginField {
    const PluginParam* param = nullptr;
    const wwiser::Field* field = nullptr;
    std::optional<BlockValue> block;  // the value is in the bytes of `field` there

    wwiser::FieldValue value() const;
};

struct PluginFields {
    const PluginLayout* plugin = nullptr;  // nullptr: not a plugin of the table
    std::vector<PluginField> fields;       // empty when the block isn't laid out as the table says
};

PluginFields plugin_fields(const wwiser::Object& object);  // empty for other objects

// The plugin of an effect object; nullptr for other objects and plugins not
// in the table.
const PluginLayout* effect_layout(const wwiser::Object& object);

// A bank with the Matrix Reverb block rebuilt, or nullptr if the control is already set.
std::unique_ptr<wwiser::Root> with_matrix_reverb(const wwiser::Object& effect, std::string_view property,
                                                 std::int64_t value);

std::unique_ptr<wwiser::Root> with_reflect_curve(const wwiser::Object& effect, std::uint16_t curve,
                                                 std::span<const ReflectPoint> points);

}  // namespace wq
