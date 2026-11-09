#include "explorer_view.h"

#include "blocks.h"
#include "buttons.h"
#include "explorer_model.h"
#include "gui_text.h"
#include "icons.h"
#include "session.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QShortcut>
#include <QSortFilterProxyModel>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

namespace wwgui {
ExplorerView::ExplorerView(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    filter_ = new QLineEdit(this);
    filter_->setPlaceholderText(tx(Text::CommonFilterByNameOrID));
    filter_->setClearButtonEnabled(true);
    filter_->addAction(icons::get(QStringLiteral("search")), QLineEdit::LeadingPosition);
    make_tree();

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    auto* filter_row = new QHBoxLayout;
    filter_row->setSpacing(4);
    filter_row->addWidget(filter_, 1);
    filter_row->addWidget(fold_button(tree_, this));
    layout->addLayout(filter_row);
    layout->addWidget(list_block(tree_, this), 1);

    connect(filter_, &QLineEdit::textChanged, this, &ExplorerView::apply_filter);
}

void ExplorerView::make_tree() {
    model_ = new ExplorerModel(session_, this);
    proxy_ = new QSortFilterProxyModel(this);
    proxy_->setSourceModel(model_);
    proxy_->setFilterRole(ExplorerModel::SearchRole);
    proxy_->setFilterCaseSensitivity(Qt::CaseInsensitive);
    proxy_->setRecursiveFilteringEnabled(true);

    tree_ = new QTreeView(this);
    tree_->setModel(proxy_);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    tree_->setIndentation(14);
    tree_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(ExplorerModel::Name, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(ExplorerModel::Count, QHeaderView::ResizeToContents);

    connect(tree_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& index) {
        if (const auto* target = target_at(index)) {
            emit selected(*target);
        }
    });
    auto* play = new QShortcut(QKeySequence(Qt::Key_Space), tree_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(play, &QShortcut::activated, this, [this] {
        if (const auto* target = target_at(tree_->currentIndex())) {
            emit play_requested(*target);
        }
    });
}

const Target* ExplorerView::target_at(const QModelIndex& index) const {
    return model_->target(proxy_->mapToSource(index));
}

void ExplorerView::rebuild() {
    model_->rebuild();
    // Sections stay closed; the fold button or a search opens them.
    apply_filter(filter_->text());
}

void ExplorerView::refresh() {
    model_->refresh();
}

void ExplorerView::apply_filter(const QString& text) {
    proxy_->setFilterFixedString(text.trimmed());
    if (text.trimmed().size() >= 2) {
        tree_->expandAll();
    }
}

void ExplorerView::reveal(const wwiser::Object& object) {
    const QModelIndex source = model_->index_of(object);
    if (!source.isValid()) {
        return;
    }
    if (!filter_->text().isEmpty()) {
        filter_->clear();
    }
    const QModelIndex index = proxy_->mapFromSource(source);
    const QSignalBlocker block(tree_->selectionModel());
    for (QModelIndex up = index.parent(); up.isValid(); up = up.parent()) {
        tree_->expand(up);
    }
    tree_->setCurrentIndex(index);
    tree_->scrollTo(index, QAbstractItemView::PositionAtCenter);
}

}  // namespace wwgui
