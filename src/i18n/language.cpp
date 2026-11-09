#include "i18n/language.h"

namespace wwtools::i18n {

std::string_view code(Language language) {
    switch (language) {
        case Language::Russian: return "ru";
        case Language::English: return "en";
    }
    return {};
}

std::optional<Language> from_code(std::string_view text) {
    for (const Language language : kLanguages) {
        if (code(language) == text) {
            return language;
        }
    }
    return std::nullopt;
}

std::string_view native_name(Language language) {
    switch (language) {
        case Language::Russian: return "Русский";
        case Language::English: return "English";
    }
    return {};
}

}  // namespace wwtools::i18n
