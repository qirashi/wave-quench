#include "gui_text.h"

#include "application.h"

#include <QLocale>

namespace wwgui {

Language chosen_language(const QString& code) {
    if (const auto language = wwtools::i18n::from_code(code.toStdString())) {
        return *language;
    }
    switch (QLocale::system().language()) {
        case QLocale::Russian:
        case QLocale::Belarusian:
        case QLocale::Kazakh: return Language::Russian;
        default: return Language::English;
    }
}

Language ui_language() {
    static const Language language = chosen_language(wwgui::language());
    return language;
}

QString tx(Text key) {
    return tx(ui_language(), key);
}

QString tx(Language language, Text key) {
    const std::string_view text = wwtools::i18n::text(language, key);
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}  // namespace wwgui
