#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// Parameter blocks of the Audiokinetic effect plugins: what each plugin
// stores in a bank (CAkFxShareSet / CAkFxCustom) and the Wwise property of
// every value. Found by building effects with Wwise 2019.2.9, one property
// changed at a time: values are stored as they are, in this order. Shared by
// the project export and, later, by effect editing and playback.

namespace wwtools {

enum class ParamKind : std::uint8_t {
    Real,
    Int,
    Bool,
    GameParameter,  // id of a game parameter the plugin writes (Meter output)
};

enum class ParamEncoding : std::uint8_t { F32, U32, U8 };

struct PluginParam {
    std::string_view name;  // Wwise property
    ParamKind kind;
    ParamEncoding encoding;
    float default_value;
    std::int16_t rtpc_id;  // AudioEnginePropertyID: id of the property in RTPCs and states; -1 none
};

struct EffectPlugin {
    std::int64_t number;  // plugin id >> 16, company 0 (Audiokinetic)
    std::string_view name;
    std::span<const PluginParam> params;
};

// Plugin id of a bank (fxID): number in the high word, company and type below.
struct PluginId {
    std::int64_t number = 0;
    std::int64_t company = 0;
    std::int64_t type = 0;  // 2 source, 3 effect, 7 audio device...

    static PluginId from(std::int64_t fx_id) noexcept;
};

// An effect plugin whose parameter block is known; nullptr otherwise.
const EffectPlugin* effect_plugin(std::int64_t fx_id) noexcept;

std::size_t params_size(const EffectPlugin& plugin) noexcept;

const PluginParam* param_by_rtpc_id(const EffectPlugin& plugin, std::int64_t rtpc_id) noexcept;

struct PluginValue {
    const PluginParam* param;
    double value;
};

// Values of a parameter block; nullopt when its size isn't the plugin's.
std::optional<std::vector<PluginValue>> decode_params(const EffectPlugin& plugin,
                                                      std::span<const std::uint8_t> block);

}  // namespace wwtools
