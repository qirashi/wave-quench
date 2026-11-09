#pragma once

#include <optional>
#include <string_view>

// The languages of the program's texts (texts.h). The texts are written in
// Russian first; a language is added with its table (docs/localization.md).

namespace wwtools::i18n {

enum class Language { Russian, English };

inline constexpr Language kLanguages[] = {Language::Russian, Language::English};

// "ru", "en": as the settings keep it.
std::string_view code(Language language);
std::optional<Language> from_code(std::string_view code);

// The name in the language itself, so it is found whatever language is shown.
std::string_view native_name(Language language);

}  // namespace wwtools::i18n
