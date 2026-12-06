#pragma once

#include <QList>

class QFrame;
class QLabel;
class QString;
class QWidget;

// The dock panels have a draggable title bar and a body on a darker ground.

namespace wq::gui {

// The title of a card, styled as such.
QLabel* card_title(const QString& text, QWidget* parent);

// The head: the widgets given from the left; a stretch goes before the
// first null one, so what follows it is on the right.
QFrame* card_head(const QList<QWidget*>& widgets, QWidget* parent);

// The body: the content with the margins of a card.
QFrame* card_body(QWidget* content, QWidget* parent);

}  // namespace wq::gui
