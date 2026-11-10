#include "card.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

namespace wq::gui {

QLabel* card_title(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("cardTitle"));
    return label;
}

QFrame* card_head(std::initializer_list<QWidget*> widgets, QWidget* parent) {
    auto* head = new QFrame(parent);
    head->setObjectName(QStringLiteral("cardHead"));
    auto* layout = new QHBoxLayout(head);
    layout->setContentsMargins(10, 3, 4, 3);
    layout->setSpacing(6);
    bool stretched = false;
    for (QWidget* widget : widgets) {
        if (widget) {
            widget->setParent(head);
            layout->addWidget(widget);
        } else if (!stretched) {
            layout->addStretch();
            stretched = true;
        }
    }
    if (!stretched) {
        layout->addStretch();
    }
    head->setFixedHeight(32);
    return head;
}

QFrame* card_body(QWidget* content, QWidget* parent) {
    auto* body = new QFrame(parent);
    body->setObjectName(QStringLiteral("cardBody"));
    auto* layout = new QVBoxLayout(body);
    layout->setContentsMargins(8, 8, 8, 8);
    content->setParent(body);
    layout->addWidget(content);
    return body;
}

QWidget* card(QFrame* head, QFrame* body, QWidget* parent) {
    auto* frame = new QWidget(parent);
    auto* layout = new QVBoxLayout(frame);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(head);
    layout->addWidget(body, 1);
    return frame;
}

}  // namespace wq::gui
