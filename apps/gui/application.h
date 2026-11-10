#pragma once

#include <QString>

class QApplication;
class QSettings;
class QWidget;

// Application setup after Texture Core (nvtt-converter, Application.cpp):
// its style, color schemes and settings file.

namespace wq::gui {

// Names, the interface language, style, the chosen color scheme with the
// Windows accent, the icon.
void initialize_application(QApplication& app);

// %APPDATA%\WaveQuench\WaveQuench.ini. The settings of the program under its
// old name (%APPDATA%\Wwiser Tools) are taken over once, see
// initialize_application.
QSettings& settings();

// The color scheme: "dark", "light", or empty for the system's, followed as
// it changes. A change takes effect at once.
QString theme();
void set_theme(const QString& theme);

// The interface language setting: a code of src/i18n/language.h ("ru", "en")
// or empty for the system's (gui_text.h). It is read once at start: a change
// takes effect after a restart.
QString language();
void set_language(const QString& language);

void show_about(QWidget* parent);

}  // namespace wq::gui
