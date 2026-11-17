#include "switch_assign_list.h"

#include "style.h"

#include <QDropEvent>
#include <QHeaderView>

#include <algorithm>

namespace wq::gui {
namespace {

constexpr int kIdRole = Qt::UserRole + 1;  // a value: its switch id; a child: its object id

}  // namespace

SwitchAssignList::SwitchAssignList(QWidget* parent) : QTreeWidget(parent) {
    setColumnCount(2);
    setHeaderHidden(true);
    setRootIsDecorated(false);
    setUniformRowHeights(true);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setDragEnabled(true);
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    setDropIndicatorShown(true);
    setDragDropMode(QAbstractItemView::DragDrop);
    setDefaultDropAction(Qt::MoveAction);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    header()->setStretchLastSection(true);
    header()->setSectionResizeMode(0, QHeaderView::Stretch);
    header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    header()->setStretchLastSection(false);
    connect(this, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        if (item->parent()) {
            emit opened(item->data(0, kIdRole).toLongLong());
        }
    });
}

QTreeWidgetItem* SwitchAssignList::add_value(std::int64_t value, const QString& title) {
    auto* item = new QTreeWidgetItem(this);
    item->setText(0, title);
    item->setData(0, kIdRole, QVariant::fromValue<qlonglong>(value));
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsDropEnabled);
    QFont bold = item->font(0);
    bold.setBold(true);
    item->setFont(0, bold);
    item->setExpanded(true);
    return item;
}

void SwitchAssignList::add_child(QTreeWidgetItem* value, std::int64_t child, const QIcon& icon, const QString& title,
                                 const QString& note) {
    auto* item = new QTreeWidgetItem(value);
    item->setIcon(0, icon);
    item->setText(0, title);
    item->setText(1, note);
    item->setForeground(1, colors::muted());
    item->setData(0, kIdRole, QVariant::fromValue<qlonglong>(child));
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
    value->setExpanded(true);
}

void SwitchAssignList::fit_height() {
    int rows = 0;
    for (int i = 0; i < topLevelItemCount(); ++i) {
        rows += 1 + topLevelItem(i)->childCount();
    }
    const int row = std::max(sizeHintForRow(0), fontMetrics().height() + 6);
    setFixedHeight(rows * row + 2 * frameWidth() + 4);
}

Qt::DropActions SwitchAssignList::supportedDropActions() const {
    return Qt::MoveAction | Qt::CopyAction;
}

// The value under the point: the row of a value, or the value of a child row.
QTreeWidgetItem* SwitchAssignList::value_at(const QPoint& position) const {
    QTreeWidgetItem* item = itemAt(position);
    return item && item->parent() ? item->parent() : item;
}

bool SwitchAssignList::has_child(const QTreeWidgetItem* value, std::int64_t child) {
    for (int i = 0; i < value->childCount(); ++i) {
        if (value->child(i)->data(0, kIdRole).toLongLong() == child) {
            return true;
        }
    }
    return false;
}

void SwitchAssignList::dragMoveEvent(QDragMoveEvent* event) {
    const QTreeWidgetItem* dragged = currentItem();
    const QTreeWidgetItem* target = value_at(event->position().toPoint());
    if (event->source() != this || !dragged || !dragged->parent() || !target || target == dragged->parent()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
}

void SwitchAssignList::dropEvent(QDropEvent* event) {
    const QTreeWidgetItem* dragged = currentItem();
    const QTreeWidgetItem* target = value_at(event->position().toPoint());
    event->setDropAction(Qt::IgnoreAction);  // the edit rebuilds the list
    event->accept();
    if (event->source() != this || !dragged || !dragged->parent() || !target || target == dragged->parent()) {
        return;
    }
    const auto child = dragged->data(0, kIdRole).toLongLong();
    const auto from = dragged->parent()->data(0, kIdRole).toLongLong();
    const auto to = target->data(0, kIdRole).toLongLong();
    const bool copy = (event->modifiers() & Qt::ControlModifier) != 0;
    const auto new_from = copy ? 0 : from;
    const auto new_to = has_child(target, child) ? 0 : to;
    if (new_from == 0 && new_to == 0) {
        return;  // nothing changes
    }
    emit moved(child, new_from, new_to);
}

}  // namespace wq::gui
