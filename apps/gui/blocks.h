#pragma once

#include <QAbstractItemView>
#include <QFrame>
#include <QSplitter>
#include <QVBoxLayout>

// The rounded blocks of the style (style.cpp, #listBlock and #textBlock):
// a list or a text panel is put into one and drawn transparent inside it.

namespace wq::gui {

inline QFrame* block(QWidget* content, const QString& name, QWidget* parent) {
    auto* frame = new QFrame(parent);
    frame->setObjectName(name);
    auto* layout = new QVBoxLayout(frame);
    layout->setContentsMargins(1, 1, 1, 1);
    layout->setSpacing(0);
    if (auto* framed = qobject_cast<QFrame*>(content)) {
        framed->setFrameShape(QFrame::NoFrame);
    }
    layout->addWidget(content);
    return frame;
}

inline QFrame* list_block(QAbstractItemView* view, QWidget* parent) {
    return block(view, QStringLiteral("listBlock"), parent);
}

inline QFrame* text_block(QWidget* text, QWidget* parent) {
    return block(text, QStringLiteral("textBlock"), parent);
}

// The content of a screen and its inspector, side by side.
inline QSplitter* with_inspector(QWidget* content, QWidget* inspector, QWidget* parent) {
    auto* splitter = new QSplitter(Qt::Horizontal, parent);
    splitter->setHandleWidth(8);
    splitter->setChildrenCollapsible(false);
    splitter->addWidget(content);
    splitter->addWidget(inspector);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 0);
    splitter->setSizes({900, 360});
    return splitter;
}

}  // namespace wq::gui
