#include "buttons.hpp"

#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QToolButton>

namespace wwgui {
namespace {

QToolButton* text_button(const QString& name, const QString& text, QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setObjectName(name);
    button->setText(text);
    button->setCheckable(true);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

}  // namespace

QToolButton* chip(const QString& text, QWidget* parent) {
    return text_button(QStringLiteral("chip"), text, parent);
}

QToolButton* segment(const QString& text, QWidget* parent) {
    QToolButton* button = text_button(QStringLiteral("segment"), text, parent);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return button;
}

QFrame* segmented(std::initializer_list<QToolButton*> buttons, QWidget* parent) {
    auto* track = new QFrame(parent);
    track->setObjectName(QStringLiteral("segmented"));
    auto* layout = new QHBoxLayout(track);
    layout->setContentsMargins(3, 3, 3, 3);
    layout->setSpacing(3);
    auto* group = new QButtonGroup(track);
    for (QToolButton* button : buttons) {
        button->setParent(track);
        layout->addWidget(button);
        group->addButton(button);
    }
    return track;
}

void make_round(QToolButton* button, const QString& kind, int size) {
    button->setObjectName(kind);
    button->setFixedSize(size, size);
    button->setCursor(Qt::PointingHandCursor);
}

}  // namespace wwgui
