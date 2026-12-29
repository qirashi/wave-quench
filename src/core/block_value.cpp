#include "core/block_value.h"

#include <wwiser/errors.h>
#include <wwiser/reader.h>
#include <wwiser/writer.h>

#include <algorithm>
#include <format>
#include <span>

namespace wq {
namespace {

std::size_t type_size(wwiser::FieldType type) {
    switch (type) {
        case wwiser::FieldType::F32:
        case wwiser::FieldType::U32:
        case wwiser::FieldType::S32: return 4;
        case wwiser::FieldType::U16: return 2;
        case wwiser::FieldType::U8: return 1;
        default: throw wwiser::Error(std::format("a block value can't be {}", wwiser::type_name(type)));
    }
}

std::span<const std::uint8_t> value_bytes(const wwiser::Field& field, const BlockValue& at) {
    const auto bytes = field.bytes();
    const std::size_t size = type_size(at.type);
    if (field.type() != wwiser::FieldType::Gap || at.offset > bytes.size() || size > bytes.size() - at.offset) {
        throw wwiser::Error(std::format("{} isn't in the bytes of {}", at.name, field.name()));
    }
    return bytes.subspan(at.offset, size);
}

}  // namespace

wwiser::FieldValue read_block_value(const wwiser::Field& field, const BlockValue& at) {
    const auto bytes = value_bytes(field, at);
    wwiser::Reader reader({bytes.begin(), bytes.end()});
    reader.set_big_endian(field.root().big_endian());
    switch (at.type) {
        case wwiser::FieldType::F32: return static_cast<double>(reader.f32());
        case wwiser::FieldType::S32: return std::int64_t{reader.s32()};
        case wwiser::FieldType::U16: return std::int64_t{reader.u16()};
        case wwiser::FieldType::U8: return std::int64_t{reader.u8()};
        default: return std::int64_t{reader.u32()};
    }
}

std::vector<std::uint8_t> with_block_value(const wwiser::Field& field, const BlockValue& at,
                                           const wwiser::FieldValue& value) {
    const auto old = value_bytes(field, at);
    const auto encoded = wwiser::encode_field(field.root(), at.type, value);  // throws if it doesn't fit
    if (encoded.size() != old.size()) {
        throw wwiser::Error(std::format("{} must keep its size", at.name));
    }
    const auto bytes = field.bytes();
    std::vector<std::uint8_t> result(bytes.begin(), bytes.end());
    std::ranges::copy(encoded, result.begin() + static_cast<std::ptrdiff_t>(at.offset));
    return result;
}

}  // namespace wq
