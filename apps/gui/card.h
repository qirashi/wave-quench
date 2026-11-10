#pragma once

#include <initializer_list>

class QFrame;
class QLabel;
class QString;
class QWidget;

// The panels of the window are cards on a darker ground: a head with the
// title (it drags a widget out) and the body under it. The widgets of the
// sides get the head as their title bar and the body as their content; the
// panels of the middle are both in one frame.

namespace wq::gui {

// The title of a card, styled as such.
QLabel* card_title(const QString& text, QWidget* parent);

// The head: the widgets given from the left; a stretch goes before the
// first null one, so what follows it is on the right.
QFrame* card_head(std::initializer_list<QWidget*> widgets, QWidget* parent);

// The body: the content with the margins of a card.
QFrame* card_body(QWidget* content, QWidget* parent);

// A head and a body in one column.
QWidget* card(QFrame* head, QFrame* body, QWidget* parent);

}  // namespace wq::gui
