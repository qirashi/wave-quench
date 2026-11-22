#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// JSON for the files of the program (the mod project): a value, reading and
// writing. Numbers keep integers exact: int64, uint64 above it, else double.

namespace wq::json {

struct Value;
using Array = std::vector<Value>;
using Object = std::vector<std::pair<std::string, Value>>;  // in file order

struct Value {
    std::variant<std::nullptr_t, bool, std::int64_t, std::uint64_t, double, std::string, Array, Object> data;

    Value() : data(nullptr) {}
    template <class T>
    Value(T value)  // NOLINT: a value converts like the JSON it is
        : data(std::move(value)) {}

    template <class T>
    const T* as() const noexcept {
        return std::get_if<T>(&data);
    }
    // The member `key` of an object; nullptr if there's none or it isn't one.
    const Value* find(std::string_view key) const noexcept;
};

// Throws std::runtime_error with the offset of the error.
Value parse(std::string_view text);
// Indented by two spaces. Throws std::runtime_error for a NaN or infinity.
std::string write(const Value& value);

}  // namespace wq::json
