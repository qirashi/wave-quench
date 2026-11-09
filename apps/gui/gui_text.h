#pragma once

#include "i18n/texts.h"

#include <QString>

// The texts of the windows: every one is a key of src/i18n/texts.h, its words
// are in the tables of the languages there.

namespace wwgui {

using wwtools::i18n::Language;
using wwtools::i18n::Text;

// The language chosen in the settings, or the system's: Russian on a Russian,
// Belarusian or Kazakh Windows, English elsewhere.
Language chosen_language(const QString& code);

// The interface language, read once at start: the windows set their texts as
// they are made, so another one takes a restart.
Language ui_language();

// The text in the interface language; %1, %2… for QString::arg.
QString tx(Text key);
QString tx(Language language, Text key);

}  // namespace wwgui
