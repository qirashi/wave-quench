#include "application.h"

#include "gui_text.h"
#include "name_base_store.h"
#include "style.h"
#include "title_bar.h"
#include "version.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QIcon>
#include <QMessageBox>
#include <QPointer>
#include <QSettings>
#include <QStyleHints>
#include <QTimer>
#include <QTranslator>

#include <memory>

namespace wq::gui {
namespace {

const QString kThemeKey = QStringLiteral("ui/theme");
const QString kAccentKey = QStringLiteral("ui/accent");
const QString kLanguageKey = QStringLiteral("ui/language");
const QString kAppName = QStringLiteral("Wave Quench");
// The folder and the file of the settings.
const QString kSettingsName = QStringLiteral("WaveQuench");
// The name of the program before Wave Quench.
const QString kOldSettingsName = QStringLiteral("Wwiser Tools");

QString settings_file(const QString& name) {
    return QSettings(QSettings::IniFormat, QSettings::UserScope, name, name).fileName();
}

// Before 0.5 the program was called Wwiser Tools: if there are no settings
// yet, its settings and the user's name bases are copied over. The old folder
// stays as it was.
void take_over_old_settings() {
    const QString file = settings_file(kSettingsName);
    const QString old_file = settings_file(kOldSettingsName);
    if (QFileInfo::exists(file) || !QFileInfo::exists(old_file)) {
        return;
    }
    if (!QDir().mkpath(QFileInfo(file).path()) || !QFile::copy(old_file, file)) {
        qWarning("Couldn't copy the settings %s to %s", qPrintable(old_file), qPrintable(file));
        return;
    }
    take_over_old_bases(QFileInfo(old_file).dir().filePath(QStringLiteral("names")));
}

// Unknown leaves the scheme to Windows.
void request_color_scheme(const QString& chosen) {
    QGuiApplication::styleHints()->setColorScheme(chosen == QLatin1StringView("dark")    ? Qt::ColorScheme::Dark
                                                  : chosen == QLatin1StringView("light") ? Qt::ColorScheme::Light
                                                                                         : Qt::ColorScheme::Unknown);
}

void apply_preferred_color_scheme(const QString& chosen_theme, const QString& chosen_accent) {
    const bool dark = chosen_theme == QLatin1StringView("dark") ||
                      (chosen_theme != QLatin1StringView("light") &&
                       QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
    apply_color_scheme(dark, true, chosen_accent);
}

// Ours are in src/i18n; Qt's own texts (standard buttons, menus of text
// fields) are English, its Russian ones come with the program. The
// translator lives as long as the application, its parent.
void install_qt_texts(QApplication& app) {
    static QPointer<QTranslator> installed;
    if (installed) {
        QCoreApplication::removeTranslator(installed);
        delete installed.data();
    }
    if (ui_language() != Language::Russian) {
        return;
    }
    const QString file = QStringLiteral(":/i18n/qtbase_ru.qm");
    auto translator = std::make_unique<QTranslator>();
    if (!translator->load(file)) {
        qWarning("No translation %s", qPrintable(file));
        return;
    }
    translator->setParent(&app);
    installed = translator.release();
    QCoreApplication::installTranslator(installed);
}

}  // namespace

void initialize_application(QApplication& app) {
    take_over_old_settings();
    QCoreApplication::setOrganizationName(kSettingsName);
    QCoreApplication::setApplicationName(kSettingsName);
    QCoreApplication::setApplicationVersion(QStringLiteral(WAVEQUENCH_VERSION));
    QGuiApplication::setApplicationDisplayName(kAppName);
#ifdef _WIN32
    // A winId() before a window is shown would make its siblings native, the
    // title bar among them (see TitleBar.cpp of Texture Core).
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
#endif
    install_qt_texts(app);

    install_style(app);
    install_dialog_title_bars(app);
    // Qt may tell of the request only later, so it isn't asked what's chosen. It
    // resets the palette when the scheme changes, so ours goes back on afterwards.
    request_color_scheme(theme());
    apply_preferred_color_scheme(theme(), accent());
    QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, &app,
                     [] { QTimer::singleShot(0, qApp, [] { apply_preferred_color_scheme(theme(), accent()); }); });

    QApplication::setWindowIcon(QIcon(QStringLiteral(":/app/icon/WaveQuench.ico")));
}

QSettings& settings() {
    static QSettings instance(QSettings::IniFormat, QSettings::UserScope, kSettingsName, kSettingsName);
    return instance;
}

QString theme() {
    return settings().value(kThemeKey).toString();
}

void set_theme(const QString& theme) {
    settings().setValue(kThemeKey, theme);
    settings().sync();
    request_color_scheme(theme);
    apply_preferred_color_scheme(theme, accent());
}

QString accent() {
    return settings().value(kAccentKey).toString();
}

void set_accent(const QString& accent) {
    settings().setValue(kAccentKey, accent);
    settings().sync();
    apply_preferred_color_scheme(theme(), accent);
}

QString language() {
    return settings().value(kLanguageKey).toString();
}

bool set_language(const QString& language) {
    if (language == wq::gui::language()) {
        return false;
    }
    const Language previous = ui_language();
    settings().setValue(kLanguageKey, language);
    settings().sync();
    const Language next = chosen_language(language);
    if (next == previous) {
        return false;
    }
    set_ui_language(next);
    install_qt_texts(*qApp);
    refresh_ui_texts();
    return true;
}

void show_about(QWidget* parent) {
    QMessageBox box(parent);
    box.setWindowTitle(tx(Text::AppAbout));
    box.setIconPixmap(QApplication::windowIcon().pixmap(64, 64));
    box.setTextFormat(Qt::RichText);
    box.setText(QStringLiteral("<h3>%1 %2</h3>").arg(kAppName, QStringLiteral(WAVEQUENCH_VERSION)));
    box.setInformativeText(tx(Text::AppModdingSoundBanksBnkPck)
                               .arg(QStringLiteral(WAVEQUENCH_WWISERLIB_VERSION), QString::fromLatin1(qVersion())));
    if (auto* layout = qobject_cast<QGridLayout*>(box.layout())) {
        layout->addItem(new QSpacerItem(490, 0), layout->rowCount(), 0, 1, layout->columnCount());
    }
    box.exec();
}

}  // namespace wq::gui
