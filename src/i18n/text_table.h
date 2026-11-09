#pragma once

#include "i18n/texts.h"

#include <array>
#include <cstddef>
#include <stdexcept>
#include <string_view>

// The tables of the languages: one entry per key, in any order. They are
// checked while building: a key twice doesn't build, a key missing fails
// `complete`.

namespace wwtools::i18n::detail {

struct Entry {
    Text key;
    std::string_view text;
};

using Table = std::array<std::string_view, kTextCount>;

template <std::size_t N>
consteval Table make_table(const Entry (&entries)[N]) {
    Table table{};
    for (const Entry& entry : entries) {
        std::string_view& slot = table[static_cast<std::size_t>(entry.key)];
        if (!slot.empty() || entry.text.empty()) {
            throw std::logic_error("a key twice or an empty text");  // a build error in consteval
        }
        slot = entry.text;
    }
    return table;
}

consteval bool complete(const Table& table) {
    for (const std::string_view text : table) {
        if (text.empty()) {
            return false;
        }
    }
    return true;
}

const Table& russian();
const Table& english();

}  // namespace wwtools::i18n::detail
