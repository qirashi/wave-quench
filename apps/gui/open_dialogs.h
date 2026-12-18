#pragma once

#include <QString>
#include <QStringList>

class QWidget;

// Windows and Linux support selecting several folders. Empty: cancelled.

namespace wq::gui {

// Banks, packages and .wem.
QStringList choose_files(QWidget* parent, const QString& title, const QString& start);

// One or more folders.
QStringList choose_folders(QWidget* parent, const QString& title, const QString& start);

// One folder.
QString choose_folder(QWidget* parent, const QString& title, const QString& start);

}  // namespace wq::gui
