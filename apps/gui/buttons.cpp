#include "buttons.h"

#include "gui_text.h"
#include "icons.h"

#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QToolButton>
#include <QTreeView>

namespace wq::gui {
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

bool any_section_open(const QTreeView* tree) {
    const QAbstractItemModel* model = tree->model();
    for (int row = 0; model && row < model->rowCount(); ++row) {
        if (tree->isExpanded(model->index(row, 0))) {
            return true;
        }
    }
    return false;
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

QToolButton* fold_button(QTreeView* tree, QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setAutoRaise(true);
    button->setCursor(Qt::PointingHandCursor);
    const auto update = [button, tree] {
        const bool open = any_section_open(tree);
        button->setIcon(icons::get(open ? QStringLiteral("collapse-all") : QStringLiteral("expand-all")));
        button->setToolTip(open ? tx(Text::ButtonsCollapseAllSections) : tx(Text::ButtonsExpandAllSections));
    };
    QObject::connect(button, &QToolButton::clicked, tree, [tree, update] {
        if (any_section_open(tree)) {
            tree->collapseAll();
        } else {
            tree->expandToDepth(0);
        }
        update();
    });
    // expandAll() and collapseAll() don't report each row: the model's
    // changes and a click on a row's arrow do.
    QObject::connect(tree, &QTreeView::expanded, button, update);
    QObject::connect(tree, &QTreeView::collapsed, button, update);
    QAbstractItemModel* model = tree->model();
    QObject::connect(model, &QAbstractItemModel::modelReset, button, update);
    QObject::connect(model, &QAbstractItemModel::layoutChanged, button, update);
    QObject::connect(model, &QAbstractItemModel::rowsInserted, button, update);
    update();
    return button;
}

}  // namespace wq::gui
