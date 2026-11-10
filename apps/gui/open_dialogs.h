#pragma once

#include <QString>
#include <QStringList>

class QWidget;

// The system windows for opening. On Windows the folder window takes several
// folders at once; elsewhere it is QFileDialog's. Empty: cancelled.

namespace wq::gui {

// Banks, packages and .wem.
QStringList choose_files(QWidget* parent, const QString& title, const QString& start);

// One or more folders.
QStringList choose_folders(QWidget* parent, const QString& title, const QString& start);

// One folder.
QString choose_folder(QWidget* parent, const QString& title, const QString& start);

}  // namespace wq::gui
