#pragma once

#include <wwiser/node.h>
#include <wwiser/value.h>

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

// A value inside the bytes of a gap field: a parameter of a plugin block the
// bank tree keeps as bytes (core/effects.h). It is read and written there as
// the bank stores values of its type.

namespace wq {

struct BlockValue {
    std::size_t offset = 0;                           // in the bytes of the field
    wwiser::FieldType type = wwiser::FieldType::U32;  // F32, U32, S32, U16 or U8
    std::string_view name;                            // from a table: it outlives the edits

    friend bool operator==(const BlockValue&, const BlockValue&) = default;
};

// Throws wwiser::Error if the value isn't in the field's bytes.
wwiser::FieldValue read_block_value(const wwiser::Field& field, const BlockValue& at);

// The bytes of the field with the value there. Throws wwiser::Error if it
// doesn't fit the type or isn't in the bytes.
std::vector<std::uint8_t> with_block_value(const wwiser::Field& field, const BlockValue& at,
                                           const wwiser::FieldValue& value);

}  // namespace wq
