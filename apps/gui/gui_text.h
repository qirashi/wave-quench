#pragma once

#include "i18n/texts.h"

#include <QString>
#include <QVariant>

#include <functional>

class QComboBox;
class QFormLayout;
class QObject;
class QWidget;

// The texts of the windows: every one is a key of src/i18n/texts.h, its words
// are in the tables of the languages there.

namespace wq::gui {

using wq::i18n::Language;
using wq::i18n::Text;

// The language chosen in the settings, or the system's: Russian on a Russian,
// Belarusian or Kazakh Windows, English elsewhere.
Language chosen_language(const QString& code);

// The currently active interface language.
Language ui_language();
void set_ui_language(Language language);
void refresh_ui_texts();
void bind_ui_text(QObject* owner, std::function<void()> update);
void add_localized_item(QComboBox& combo, Text key, const QVariant& data = {});
void add_localized_row(QFormLayout& form, Text key, QWidget* field);

QString tx(Text key);

// Bind fixed UI text. For state-dependent text, bind the code that computes it.
template <class T, class Owner>
T* localized(T* object, Text key, void (Owner::*setter)(const QString&)) {
    bind_ui_text(object, [object, key, setter] { (object->*setter)(tx(key)); });
    return object;
}

template <class T>
T* localized(T* object, Text key) {
    return localized(object, key, &T::setText);
}

// The text in the interface language; %1, %2… for QString::arg.
QString tx(Language language, Text key);

}  // namespace wq::gui
