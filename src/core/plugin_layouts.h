#pragma once

#include "core/value_spec.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// Parameter blocks of plugins: what an effect plugin (CAkFxShareSet /
// CAkFxCustom) or a source plugin (the CAkFxCustom of a sound) stores in a
// bank, the project property of every value and how the property editor
// shows it (labels, groups, ranges and named values from the plugin's
// description in the authoring tools 2019.2–2026.1). Legacy layouts store
// values sequentially; newer layouts may bind explicit byte offsets or bitfields.
// Shared by the project export, the property editor
// and, later, by playback.

namespace wq {

enum class ParamKind : std::uint8_t {
    Real,
    Real64,
    Int,
    Int16,
    Bool,
    GameParameter,  // id of a game parameter the plugin writes (Meter output)
};

enum class ParamEncoding : std::uint8_t {
    F32,
    U32,
    I32,
    U16,
    U8,
    Flag,  // u8, true is 0xFF
};

struct PluginParam {
    std::string_view name;  // project property
    ParamKind kind;
    ParamEncoding encoding;
    float default_value;
    std::int16_t rtpc_id;  // AudioEnginePropertyID: id of the property in RTPCs and states; -1 none
    std::string_view label;  // as the authoring tool shows it; the name if none
    std::string_view group;  // where it shows it; empty: no group
    ValueSpec edit;
    bool modern_only = false;  // absent from the Wwise 2019.2 authoring schema
    // Non-sequential layouts can bind a logical property to a byte offset or a bit of a word.
    int byte_offset = -1;
    int bit = -1;
};

std::size_t encoding_size(ParamEncoding encoding) noexcept;

// Plugin id of a bank (fxID): number in the high word, company and type below.
struct PluginId {
    std::int64_t number = 0;
    std::int64_t company = 0;
    std::int64_t type = 0;  // 2 source, 3 effect, 7 audio device...

    static PluginId from(std::int64_t fx_id) noexcept;
};

inline constexpr std::int64_t kPluginSource = 2;
inline constexpr std::int64_t kPluginEffect = 3;

// How the parameter block is laid out.
enum class LayoutSource : std::uint8_t {
    Built,         // fixed-size block with a known property layout
    Prefix,        // fixed parameter prefix followed by plugin-owned variable-length data
    MatrixReverb,  // 29-byte prefix plus 4/8/12/16 custom delay floats when enabled
    ParametricEQ,  // variable band count and packed enable flags
    Meter,         // mode and scope share one field in the parsed bank
    Unknown,       // the plugin is known by name only: its properties keep their defaults
};

struct PluginLayout {
    PluginId id;
    std::string_view name;
    std::span<const PluginParam> params;
    LayoutSource source = LayoutSource::Built;
    std::span<const std::uint8_t> trailer{};  // fixed format bytes outside the property table
    std::uint32_t min_version = 0;            // 0: unbounded
    std::uint32_t max_version = 0;            // 0: unbounded
};

// The plugin of a bank plugin id, optionally selecting a layout by block size
// and bank version. Returns nullptr when the id (or version) isn't in the table.
const PluginLayout* plugin_layout(std::int64_t fx_id, std::size_t block_size = 0,
                                  std::uint32_t bank_version = 0) noexcept;

std::size_t params_size(const PluginLayout& plugin) noexcept;

const PluginParam* param_by_rtpc_id(const PluginLayout& plugin, std::int64_t rtpc_id) noexcept;

// For variable layouts, the parameters actually present in a specific block.
// Empty for an invalid block; fixed layouts return their declared parameters.
std::vector<const PluginParam*> block_params(const PluginLayout& plugin, std::span<const std::uint8_t> block,
                                             bool big_endian = false);

struct PluginValue {
    const PluginParam* param;
    double value;  // a bool is 0 or 1 whatever its encoding
};

// Values of a parameter block; nullopt when the layout is unknown or the block
// size is invalid (a Prefix layout may have trailing plugin data).
std::optional<std::vector<PluginValue>> decode_params(const PluginLayout& plugin, std::span<const std::uint8_t> block,
                                                      bool big_endian = false);

// Change a Matrix Reverb layout control, keeping the delays still present and defaulting new ones.
std::optional<std::vector<std::uint8_t>> resize_matrix_reverb(const PluginLayout& plugin,
                                                              std::span<const std::uint8_t> block,
                                                              std::string_view property, std::int64_t value,
                                                              bool big_endian = false);

}  // namespace wq
