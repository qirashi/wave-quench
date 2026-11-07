#include "application.hpp"

#include "style.hpp"
#include "version.hpp"

#include <QApplication>
#include <QIcon>
#include <QMessageBox>
#include <QSettings>
#include <QStyleHints>
#include <QTimer>

namespace wwgui {
namespace {

const QString kThemeKey = QStringLiteral("ui/theme");
const QString kAppName = QStringLiteral("Wwiser Tools");

// Unknown leaves the scheme to Windows.
void request_color_scheme(const QString& chosen) {
    QGuiApplication::styleHints()->setColorScheme(chosen == QLatin1StringView("dark")    ? Qt::ColorScheme::Dark
                                                  : chosen == QLatin1StringView("light") ? Qt::ColorScheme::Light
                                                                                         : Qt::ColorScheme::Unknown);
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

void show_about(QWidget* parent) {
    QMessageBox box(parent);
    box.setWindowTitle(QCoreApplication::translate("Application", "О программе"));
    box.setIconPixmap(QApplication::windowIcon().pixmap(64, 64));
    box.setTextFormat(Qt::RichText);
    box.setText(QStringLiteral("<h3>%1 %2</h3>").arg(kAppName, QStringLiteral(WWTOOLS_VERSION)));
    box.setInformativeText(
        QCoreApplication::translate("Application",
                                    "Модификация звуковых банков Wwise (.bnk, .pck).<br><br>"
                                    "Основана на <a href=\"https://github.com/bnnm/wwiser\">wwiser</a> (bnnm).<br>"
                                    "Звук: <a href=\"https://github.com/vgmstream/vgmstream\">vgmstream</a>, "
                                    "<a href=\"https://github.com/mackron/miniaudio\">miniaudio</a>.<br>"
                                    "Qt %1 (GNU LGPL v3). Лицензии — в папке licenses.")
            .arg(QString::fromLatin1(qVersion())));
    box.exec();
}

}  // namespace wwgui
