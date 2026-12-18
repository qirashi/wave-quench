#pragma once

#include "i18n/texts.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

// How a value is edited, told by the tables that describe values (the
// properties of objects, the parameters of plugins) instead of guessed from
// the field: a number in its range, a flag, one of named values, a bus.

namespace wq {

enum class Editor : std::uint8_t {
    Number,
    Flag,    // yes or no
    Choice,  // one of the named values
    Bus,     // any bus: the output bus, the parent of a bus
    AuxBus,  // an aux bus: user sends, reflections
};

struct ValueRange {
    double min = 0;
    double max = 0;

    // Compared as floats: banks keep most values so, -96.3 reads back as -96.30000305.
    constexpr bool contains(double value) const noexcept {
        const auto at = static_cast<float>(value);
        return at >= static_cast<float>(min) && at <= static_cast<float>(max);
    }
};

struct Choice {
    std::int64_t value = 0;
    std::string_view name;              // as the authoring tool shows it
    std::optional<i18n::Text> label{};  // shown instead of the name
};

struct ValueSpec {
    Editor editor = Editor::Number;
    std::optional<ValueRange> range;  // what the authoring tool allows
    std::span<const Choice> choices{};  // of Choice
    std::int64_t flag_on = 1;         // the stored "yes" of a Flag (0xFF in some plugins)

    constexpr const Choice* choice(std::int64_t value) const noexcept {
        const auto found = std::ranges::find(choices, value, &Choice::value);
        return found == choices.end() ? nullptr : &*found;
    }
};

}  // namespace wq
