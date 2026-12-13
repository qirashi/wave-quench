#pragma once

#include "core/property_table.h"

#include <wwiser/node.h>
#include <wwiser/value.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

// A property the bank leaves out, added to the AkPropBundle of an object's
// settings (wwiser::set_prop). As in variants.h, the edit gives the bank
// parsed again with it, and throws wwiser::Error if the result doesn't
// parse as cleanly as the bank. Randomizer ranges are added the same way.

namespace wq {

// The value as the bundle keeps it: an integer or a float
// (PropertyInfo::stored_as_integer).
wwiser::FieldValue property_value(const PropertyInfo& info, double value);

// The id of a property of property_table.h in the AkPropID table of the
// object's bank (AkModulatorPropID for a modulator); v146+ banks name some
// otherwise (older_property_name). nullopt if the table hasn't it.
std::optional<std::int64_t> property_id(const wwiser::Object& object, std::string_view name);

// The bank with the property `name` of the object `id` set to `value`.
// Throws wwiser::Error if the object has no bundle of values or the bank's
// table has no such property.
std::unique_ptr<wwiser::Root> with_property(const wwiser::Root& bank, std::int64_t id, std::string_view name,
                                            const wwiser::FieldValue& value);

std::unique_ptr<wwiser::Root> without_property(const wwiser::Root& bank, std::int64_t id, std::string_view name);

// The bank with the randomizer range of the property `name` of the object
// `id` set from `min` to `max` (offsets from its value). Throws as
// with_property().
std::unique_ptr<wwiser::Root> with_property_range(const wwiser::Root& bank, std::int64_t id, std::string_view name,
                                                  const wwiser::FieldValue& min, const wwiser::FieldValue& max);

}  // namespace wq
