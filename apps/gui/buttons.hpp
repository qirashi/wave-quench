#pragma once

#include <initializer_list>

class QFrame;
class QString;
class QToolButton;
class QWidget;

// Buttons drawn by the style sheet of the window (style.cpp, buttonStyle):
// each kind is named by its object name.

namespace wwgui {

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

}  // namespace wwgui
