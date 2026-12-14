#include "gui_text.h"

#include "application.h"

#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLocale>
#include <QObject>

#include <atomic>
#include <utility>

namespace wq::gui {

Language chosen_language(const QString& code) {
    if (const auto language = wq::i18n::from_code(code.toStdString())) {
        return *language;
    }
    switch (QLocale::system().language()) {
        case QLocale::Russian:
        case QLocale::Belarusian:
        case QLocale::Kazakh: return Language::Russian;
        default: return Language::English;
    }
}

namespace {
class LanguageUpdates : public QObject {
    Q_OBJECT

signals:
    void changed();
};

LanguageUpdates& language_updates() {
    static LanguageUpdates updates;
    return updates;
}

std::atomic<Language>& active_language() {
    static std::atomic<Language> value = chosen_language(wq::gui::language());
    return value;
}
}  // namespace

Language ui_language() {
    return active_language().load();
}

void set_ui_language(Language language) {
    active_language().store(language);
}

void bind_ui_text(QObject* owner, std::function<void()> update) {
    update();
    QObject::connect(&language_updates(), &LanguageUpdates::changed, owner, std::move(update));
}

void refresh_ui_texts() {
    emit language_updates().changed();
}

void add_localized_item(QComboBox& combo, Text key, const QVariant& data) {
    const int index = combo.count();
    combo.addItem(QString(), data);
    bind_ui_text(&combo, [&combo, index, key] { combo.setItemText(index, tx(key)); });
}

void add_localized_row(QFormLayout& form, Text key, QWidget* field) {
    auto* label = localized(new QLabel, key);
    label->setBuddy(field);
    form.addRow(label, field);
}

QString tx(Text key) {
    return tx(ui_language(), key);
}

QString tx(Language language, Text key) {
    const std::string_view text = wq::i18n::text(language, key);
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}  // namespace wq::gui

#include "gui_text.moc"
