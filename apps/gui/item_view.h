#pragma once

#include <QTreeView>

namespace wq::gui {

template <class Matches>
QModelIndex find_row(const QAbstractItemModel& model, const Matches& matches, const QModelIndex& parent = {}) {
    const int count = model.rowCount(parent);
    for (int row = 0; row < count; ++row) {
        const auto index = model.index(row, 0, parent);
        if (matches(index)) {
            return index;
        }
        if (const auto child = find_row(model, matches, index); child.isValid()) {
            return child;
        }
    }
    return {};
}

inline void reveal_row(QAbstractItemView& view, const QModelIndex& index,
                       QAbstractItemView::ScrollHint hint = QAbstractItemView::EnsureVisible) {
    if (!index.isValid()) {
        return;
    }
    view.setCurrentIndex(index);
    view.scrollTo(index, hint);
}

inline void reveal_row(QTreeView& tree, const QModelIndex& index,
                       QAbstractItemView::ScrollHint hint = QAbstractItemView::EnsureVisible) {
    for (auto parent = index.parent(); parent.isValid(); parent = parent.parent()) {
        tree.expand(parent);
    }
    reveal_row(static_cast<QAbstractItemView&>(tree), index, hint);
}

}  // namespace wq::gui
