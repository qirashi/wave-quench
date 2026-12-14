#include "card.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

namespace wq::gui {
namespace {

class CardHead final : public QFrame {
public:
    using QFrame::QFrame;

    QSize sizeHint() const override { return {QFrame::sizeHint().width(), 26}; }
};

}  // namespace

QLabel* card_title(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("cardTitle"));
    return label;
}

QFrame* card_head(const QList<QWidget*>& widgets, QWidget* parent) {
    auto* head = new CardHead(parent);
    head->setObjectName(QStringLiteral("cardHead"));
    auto* layout = new QHBoxLayout(head);
    layout->setContentsMargins(10, 2, 4, 2);
    layout->setSpacing(6);
    bool stretched = false;
    for (QWidget* widget : widgets) {
        if (widget) {
            const bool expanding = widget->sizePolicy().horizontalPolicy() == QSizePolicy::Expanding;
            layout->addWidget(widget, expanding ? 3 : 0);
            stretched = stretched || expanding;
        } else {
            layout->addStretch(1);
            stretched = true;
        }
    }
    if (!stretched) {
        layout->addStretch();
    }
    return head;
}

QFrame* card_body(QWidget* content, QWidget* parent) {
    auto* body = new QFrame(parent);
    body->setObjectName(QStringLiteral("cardBody"));
    auto* layout = new QVBoxLayout(body);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->addWidget(content);
    return body;
}

}  // namespace wq::gui
