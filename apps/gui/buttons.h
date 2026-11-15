#pragma once

#include <initializer_list>

class QActionGroup;
class QFrame;
class QMenu;
class QString;
class QToolButton;
class QTreeView;
class QWidget;

// Buttons drawn by the style sheet of the window (style.cpp, buttonStyle):
// each kind is named by its object name.

namespace wq::gui {

// A checkable pill, for a filter among a few.
QToolButton* chip(const QString& text, QWidget* parent);

// A button of a segmented switch: text only, checkable, takes the width.
QToolButton* segment(const QString& text, QWidget* parent);

// The track of a segmented switch around its buttons; one of them is
// checked at a time.
QFrame* segmented(std::initializer_list<QToolButton*> buttons, QWidget* parent);

// A round button with an icon: "playButton" filled with the accent,
// "roundButton" outlined. Both show the hand over them.
void make_round(QToolButton* button, const QString& kind, int size);

// Opens the sections (the top rows) of a tree, or closes them all if one is
// open; its icon shows what the next click does.
QToolButton* fold_button(QTreeView* tree, QWidget* parent);

// Opens every row of a tree at all depths, or closes them all after that.
QToolButton* unfold_button(QTreeView* tree, QWidget* parent);

// The button of a view's filters: a click opens the menu. Its funnel is
// filled while a filter is on.
QToolButton* filter_button(QMenu* menu, QWidget* parent);
void show_filter_on(QToolButton* button, bool on);

// A titled section of a menu with choices of one kind: one of them is checked
// at a time, the first to begin with. The choice is the index of the checked
// action in the group's actions().
QActionGroup* add_choices(QMenu& menu, const QString& title, std::initializer_list<QString> texts);
int chosen(const QActionGroup& group);
void choose(QActionGroup& group, int index);

}  // namespace wq::gui
