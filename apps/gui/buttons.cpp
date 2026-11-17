#include "buttons.h"

#include "gui_text.h"
#include "style_parts.h"

#include "icons/icons.h"

#include <QActionGroup>
#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QMenu>
#include <QToolButton>
#include <QTreeView>

#include <memory>

namespace wq::gui {
namespace {

QToolButton* text_button(const QString& name, const QString& text, QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setObjectName(name);
    button->setText(text);
    button->setCheckable(true);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setCursor(Qt::PointingHandCursor);
    button->setFixedHeight(style_parts::pill_height(button->fontMetrics()));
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

QToolButton* icon_button(QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setAutoRaise(true);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

// The chevrons of the tree's own rows: right while the sections are closed,
// down while open.
void show_fold(QToolButton* button, bool open, Text close_tip, Text open_tip) {
    button->setIcon(icons::get(open ? QStringLiteral("fold-open") : QStringLiteral("fold-closed")));
    button->setToolTip(tx(open ? close_tip : open_tip));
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
    QToolButton* button = icon_button(parent);
    const auto update = [button, tree] {
        show_fold(button, any_section_open(tree), Text::ButtonsCollapseAllSections, Text::ButtonsExpandAllSections);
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

QToolButton* unfold_button(QTreeView* tree, QWidget* parent) {
    QToolButton* button = icon_button(parent);
    // Walking every row to see if all are open is slow on a big bank: the
    // button remembers its own expandAll() until a row is closed or the
    // tree gets new rows.
    auto all_open = std::make_shared<bool>(false);
    const auto update = [button, all_open] {
        show_fold(button, *all_open, Text::ButtonsCollapseAllRows, Text::ButtonsExpandAllRows);
    };
    const auto forget = [all_open, update] {
        *all_open = false;
        update();
    };
    // The new state is set after the tree changes, not flipped: collapseAll()
    // may report the rows it closes, which forgets the old one first.
    QObject::connect(button, &QToolButton::clicked, tree, [tree, all_open, update] {
        const bool open = !*all_open;
        if (open) {
            tree->expandAll();
        } else {
            tree->collapseAll();
        }
        *all_open = open;
        update();
    });
    QObject::connect(tree, &QTreeView::collapsed, button, forget);
    QAbstractItemModel* model = tree->model();
    QObject::connect(model, &QAbstractItemModel::modelReset, button, forget);
    QObject::connect(model, &QAbstractItemModel::rowsInserted, button, forget);
    update();
    return button;
}

QToolButton* filter_button(QMenu* menu, QWidget* parent) {
    QToolButton* button = icon_button(parent);
    button->setMenu(menu);
    button->setPopupMode(QToolButton::InstantPopup);
    // The arrow of a menu button: the funnel says it all.
    button->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; width: 0; }"));
    menu->setToolTipsVisible(true);
    show_filter_on(button, false);
    return button;
}

void show_filter_on(QToolButton* button, bool on) {
    button->setIcon(icons::get(on ? QStringLiteral("filter-on") : QStringLiteral("filter")));
    button->setToolTip(tx(on ? Text::ButtonsFiltersOn : Text::ButtonsFilters));
}

QActionGroup* add_choices(QMenu& menu, const QString& title, std::initializer_list<QString> texts) {
    // A title of its own: the style sheet draws a section as a bare line.
    if (!menu.isEmpty()) {
        menu.addSeparator();
    }
    QAction* heading = menu.addAction(title);
    heading->setEnabled(false);
    QFont font = heading->font();
    font.setBold(true);
    heading->setFont(font);
    auto* group = new QActionGroup(&menu);
    group->setExclusive(true);
    for (const QString& text : texts) {
        QAction* action = menu.addAction(text);
        action->setCheckable(true);
        group->addAction(action);
    }
    choose(*group, 0);
    return group;
}

int chosen(const QActionGroup& group) {
    return static_cast<int>(group.actions().indexOf(group.checkedAction()));
}

void choose(QActionGroup& group, int index) {
    const auto actions = group.actions();
    if (index >= 0 && index < actions.size()) {
        actions[index]->setChecked(true);
    }
}

}  // namespace wq::gui
