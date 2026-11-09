#include "i18n/texts.h"

#include "i18n/text_table.h"

#include <cctype>

namespace wwtools::i18n {
namespace {

const detail::Table& table(Language language) {
    switch (language) {
        case Language::Russian: return detail::russian();
        case Language::English: return detail::english();
    }
    return detail::russian();
}

bool is_digit(char c) {
    return std::isdigit(static_cast<unsigned char>(c)) != 0;
}

}  // namespace

std::string_view text(Language language, Text key) {
    return table(language)[static_cast<std::size_t>(key)];
}

std::string substitute(std::string_view pattern, std::span<const std::string> args) {
    std::string out;
    out.reserve(pattern.size());
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] != '%' || i + 1 == pattern.size() || !is_digit(pattern[i + 1])) {
            out += pattern[i];
            continue;
        }
        // Two digits when there are that many arguments, as with QString::arg.
        std::size_t end = i + 2;
        std::size_t number = static_cast<std::size_t>(pattern[i + 1] - '0');
        if (end < pattern.size() && is_digit(pattern[end])) {
            const std::size_t two = number * 10 + static_cast<std::size_t>(pattern[end] - '0');
            if (two <= args.size()) {
                number = two;
                ++end;
            }
        }
        if (number == 0 || number > args.size()) {
            out += pattern.substr(i, end - i);
        } else {
            out += args[number - 1];
        }
        i = end - 1;
    }
    return out;
}

}  // namespace wwtools::i18n
