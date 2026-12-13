#pragma once

#include <wwiser/hierarchy.h>
#include <wwiser/node.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// Readable text of tree nodes for the views: names of ids, kinds of objects.

namespace wq {

// Name of an id from the loaded names: hashname, else guidname, else the
// object path or file path. Empty when unknown.
std::string id_name(const wwiser::FieldRef& field);

// Name of a HIRC object (its id field), empty when unknown.
std::string object_name(const wwiser::Object& object);
// A label for an unnamed Sound from its single linked WAV, when known.
std::string sound_source_name(const wwiser::Object& object);

// "CAkActionPlay" -> "ActionPlay", "CAkRanSeqCntr" -> "RanSeqCntr".
std::string_view object_kind(const wwiser::Object& object);

// Readable value: the formatted value if the field has one, else the value.
std::string field_text(const wwiser::FieldRef& field);

// The HIRC object (or chunk) a node is in.
const wwiser::Object* field_owner(const wwiser::Node& node);
// "Sound 123" (its kind and id), a chunk by its name.
std::string owner_text(const wwiser::Object& object);

// ulActionType of an action as text ("Play", "Stop"...), empty if not an action.
std::string action_type(const wwiser::Object& action);

// Plugin of an effect (fxID of CAkFxShareSet, CAkFxCustom) as text
// ("Wwise Parametric EQ"), empty if not an effect.
std::string effect_plugin(const wwiser::Object& effect);
std::string reported_plugin_label(const wwiser::Names* names, std::int64_t id);

std::string_view storage_name(wwiser::MediaStorage storage);

// "12.3 KB" style sizes.
std::string size_text(std::uint64_t bytes);

}  // namespace wq
