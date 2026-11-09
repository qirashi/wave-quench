#include "application.h"

#include "gui_text.h"
#include "style.h"
#include "version.h"

#include <QApplication>
#include <QIcon>
#include <QMessageBox>
#include <QSettings>
#include <QStyleHints>
#include <QTimer>
#include <QTranslator>

#include <memory>

namespace wwgui {
namespace {

const QString kThemeKey = QStringLiteral("ui/theme");
const QString kLanguageKey = QStringLiteral("ui/language");
const QString kAppName = QStringLiteral("Wwiser Tools");

// Unknown leaves the scheme to Windows.
void request_color_scheme(const QString& chosen) {
    QGuiApplication::styleHints()->setColorScheme(chosen == QLatin1StringView("dark")    ? Qt::ColorScheme::Dark
                                                  : chosen == QLatin1StringView("light") ? Qt::ColorScheme::Light
                                                                                         : Qt::ColorScheme::Unknown);
}

// Ours are in src/i18n; Qt's own texts (standard buttons, menus of text
// fields) are English, its Russian ones come with the program. The
// translator lives as long as the application, its parent.
void install_qt_texts(QApplication& app) {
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
    QCoreApplication::installTranslator(translator.release());
}

}  // namespace

void initialize_application(QApplication& app) {
    QCoreApplication::setOrganizationName(kAppName);
    QCoreApplication::setApplicationName(kAppName);
    QCoreApplication::setApplicationVersion(QStringLiteral(WWTOOLS_VERSION));
    QGuiApplication::setApplicationDisplayName(kAppName);
    // A winId() before a window is shown would make its siblings native, the
    // title bar among them (see TitleBar.cpp of Texture Core).
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    install_qt_texts(app);

    installStyle(app);
    // Qt may tell of the request only later, so it isn't asked what's chosen. It
    // resets the palette when the scheme changes, so ours goes back on afterwards.
    const QString chosen = theme();
    request_color_scheme(chosen);
    applyColorScheme(chosen == QLatin1StringView("dark") ||
                         (chosen != QLatin1StringView("light") &&
                          QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark),
                     true);
    QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, &app, [](Qt::ColorScheme scheme) {
        QTimer::singleShot(0, qApp, [scheme] { applyColorScheme(scheme == Qt::ColorScheme::Dark, true); });
    });

    QApplication::setWindowIcon(QIcon(QStringLiteral(":/app/icon/wwiser_tools.ico")));
}

QSettings& settings() {
    // Windows paths ignore case: still %APPDATA%\wwiser tools\wwiser tools.ini.
    static QSettings instance(QSettings::IniFormat, QSettings::UserScope, kAppName, kAppName);
    return instance;
}

QString theme() {
    return settings().value(kThemeKey).toString();
}

void set_theme(const QString& theme) {
    settings().setValue(kThemeKey, theme);
    settings().sync();
    request_color_scheme(theme);
}

QString language() {
    return settings().value(kLanguageKey).toString();
}

void set_language(const QString& language) {
    settings().setValue(kLanguageKey, language);
    settings().sync();
}

void show_about(QWidget* parent) {
    QMessageBox box(parent);
    box.setWindowTitle(tx(Text::AppAbout));
    box.setIconPixmap(QApplication::windowIcon().pixmap(64, 64));
    box.setTextFormat(Qt::RichText);
    box.setText(QStringLiteral("<h3>%1 %2</h3>").arg(kAppName, QStringLiteral(WWTOOLS_VERSION)));
    box.setInformativeText(
        tx(Text::AppModdingWwiseSoundBanksBnkPck)
            .arg(QString::fromLatin1(qVersion())));
    box.exec();
}

}  // namespace wwgui
