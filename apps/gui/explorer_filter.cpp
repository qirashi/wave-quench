#include "explorer_filter.h"

#include "explorer_model.h"

namespace wq::gui {

ExplorerFilter::ExplorerFilter(ExplorerModel& model, QObject* parent) : QSortFilterProxyModel(parent), model_(model) {
    setSourceModel(&model);
}

void ExplorerFilter::set(const QString& text, Show show, Scope scope) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
#endif
    text_ = text.trimmed();
    show_ = show;
    scope_ = scope;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    invalidateRowsFilter();
#endif
}

// A row is shown when it or a row under it matches. Its file must be
// changed if only those are shown. With a search among file names, the rows
// inside a file are all shown with it.
bool ExplorerFilter::filterAcceptsRow(int row, const QModelIndex& parent) const {
    const QModelIndex index = model_.index(row, 0, parent);
    if (show_ == Show::Changed && !model_.in_changed_file(index)) {
        return false;
    }
    if (text_.isEmpty() || (scope_ == Scope::FileNames && !model_.holds_files(index))) {
        return true;
    }
    return matches_below(index);
}

bool ExplorerFilter::matches(const QModelIndex& index) const {
    return index.data(ExplorerModel::SearchRole).toString().contains(text_, Qt::CaseInsensitive);
}

// Among file names the search goes into folders only, not into files.
bool ExplorerFilter::matches_below(const QModelIndex& index) const {
    if (matches(index)) {
        return true;
    }
    const bool inside = scope_ == Scope::Everywhere || model_.target(index)->kind == Target::Kind::Folder;
    if (!inside) {
        return false;
    }
    for (int row = 0; row < model_.rowCount(index); ++row) {
        if (show_ == Show::Changed && !model_.in_changed_file(model_.index(row, 0, index))) {
            continue;
        }
        if (matches_below(model_.index(row, 0, index))) {
            return true;
        }
    }
    return false;
}

}  // namespace wq::gui
