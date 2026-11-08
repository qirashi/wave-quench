#pragma once

#include <QString>
#include <QStringList>

class QWidget;

// The system windows for opening files. On Windows the file window has a
// "Выбрать эту папку" button besides (a game folder or a language folder
// from the same window), and the folder window takes several folders at
// once; elsewhere they are QFileDialog's. Empty lists: cancelled.

namespace wwgui {

// Files, or the folder the window shows when its button is pressed.
QStringList choose_files_or_folder(QWidget* parent, const QString& title, const QString& start);

// One or more folders.
QStringList choose_folders(QWidget* parent, const QString& title, const QString& start);

}  // namespace wwgui
