#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

// Small text helpers for names, extensions and keys (ASCII only).

namespace wq {

inline std::string lowercase(std::string_view text) {
    std::string result(text);
    std::ranges::transform(result, result.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

}  // namespace wq
