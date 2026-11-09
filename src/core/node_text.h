#pragma once

#include <wwiser/hierarchy.h>
#include <wwiser/node.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// Readable text of tree nodes for the views: names of ids, kinds of objects.

namespace wwtools {

// Direct field of a node, or nullptr.
const wwiser::Field* direct_field(const wwiser::Node& node, std::string_view name);

// ulID / ulStateID of a HIRC object.
const wwiser::Field* id_field(const wwiser::Object& object);

// Name of an id from the loaded names: hashname, else guidname, else the
// Wwise object path or file path. Empty when unknown.
std::string id_name(const wwiser::Field& field);

// Name of a HIRC object (its id field), empty when unknown.
std::string object_name(const wwiser::Object& object);

// "CAkActionPlay" -> "ActionPlay", "CAkRanSeqCntr" -> "RanSeqCntr".
std::string_view object_kind(const wwiser::Object& object);

// Readable value: the formatted value if the field has one, else the value.
std::string field_text(const wwiser::Field& field);

// ulActionType of an action as text ("Play", "Stop"...), empty if not an action.
std::string action_type(const wwiser::Object& action);

// Plugin of an effect (fxID of CAkFxShareSet, CAkFxCustom) as text
// ("Wwise Parametric EQ"), empty if not an effect.
std::string effect_plugin(const wwiser::Object& effect);

std::string_view storage_name(wwiser::MediaStorage storage);

// "12.3 KB" style sizes.
std::string size_text(std::uint64_t bytes);

}  // namespace wwtools
