#pragma once

#include <QString>

class QHeaderView;
class QSplitter;
class QWidget;

// The sizes the user gives to windows, splitters and columns: kept in the
// settings ("ui/windows/…", "ui/splitters/…", "ui/columns/…") as they change
// and given back the next time the same thing is made. Call after the
// default sizes are set: a saved size wins over them.

namespace wq::gui {

// The size and place of a window: given back now, kept each time it hides.
void remember_geometry(QWidget* window, const QString& name);

// The sizes of the parts: given back now, kept each time a handle moves.
void remember_splitter(QSplitter* splitter, const QString& name);
// Keeps the sizes set by the program (setSizes doesn't count as a move).
void keep_splitter(const QSplitter& splitter, const QString& name);

// The widths of the columns the user can drag (interactive, not the
// stretched last one). The model has to be set: its columns are counted.
void remember_columns(QHeaderView* header, const QString& name);

}  // namespace wq::gui
