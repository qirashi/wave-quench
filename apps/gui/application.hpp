#pragma once

#include <QString>

class QApplication;
class QSettings;
class QWidget;

// Application setup after Texture Core (nvtt-converter, Application.cpp):
// its style, color schemes and settings file.

namespace wwgui {

// Names, style, the chosen color scheme with the Windows accent, the icon.
void initialize_application(QApplication& app);

// wwiser tools.ini in the user's application data.
QSettings& settings();

// The color scheme: "dark", "light", or empty for the system's, followed as
// it changes. A change takes effect at once.
QString theme();
void set_theme(const QString& theme);

void show_about(QWidget* parent);

}  // namespace wwgui
