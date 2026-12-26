#include "explorer_view.h"

#include <QScrollBar>

#include "application.h"
#include "blocks.h"
#include "buttons.h"
#include "explorer_filter.h"
#include "explorer_model.h"
#include "gui_text.h"
#include "item_view.h"
#include "session.h"

#include "icons/icons.h"

#include <QActionGroup>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QShortcut>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <algorithm>

namespace wq::gui {
namespace {

const QString kScopeKey = QStringLiteral("explorer/search");

}  // namespace

ExplorerView::ExplorerView(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    filter_ = new QLineEdit(this);
    localized(filter_, Text::CommonFilterByNameOrID, &QLineEdit::setPlaceholderText);
    filter_->setClearButtonEnabled(true);
    filter_->addAction(icons::get(QStringLiteral("search")), QLineEdit::LeadingPosition);
    make_tree();

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    auto* filter_row = new QHBoxLayout;
    filter_row->setSpacing(4);
    filter_row->addWidget(filter_, 1);
    filter_row->addWidget(make_filter_button());
    filter_row->addWidget(fold_button(tree_, this));
    layout->addLayout(filter_row);
    layout->addWidget(list_block(tree_, this), 1);

    connect(filter_, &QLineEdit::textChanged, this, &ExplorerView::apply_filter);
}

QToolButton* ExplorerView::make_filter_button() {
    auto* menu = new QMenu(this);
    show_ = add_choices(*menu, Text::EventsListShow, {Text::ExplorerAllFiles, Text::ExplorerChangedFiles});
    scope_ =
        add_choices(*menu, Text::ExplorerSearchIn, {Text::ExplorerSearchEverywhere, Text::ExplorerSearchFileNames});
    choose(*scope_, settings().value(kScopeKey, 0).toInt());
    filters_ = filter_button(menu, this);

    connect(show_, &QActionGroup::triggered, this, &ExplorerView::apply_filter);
    connect(scope_, &QActionGroup::triggered, this, [this] {
        settings().setValue(kScopeKey, chosen(*scope_));
        apply_filter();
    });
    return filters_;
}

void ExplorerView::make_tree() {
    model_ = new ExplorerModel(session_, this);
    proxy_ = new ExplorerFilter(*model_, this);

    tree_ = new QTreeView(this);
    tree_->setModel(proxy_);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    tree_->setIndentation(14);
    tree_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(ExplorerModel::Name, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(ExplorerModel::Count, QHeaderView::ResizeToContents);

    connect(tree_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& index) {
        if (const auto* target = target_at(index)) {
            emit selected(*target);
        }
    });
    connect(tree_->selectionModel(), &QItemSelectionModel::selectionChanged, this, &ExplorerView::limit_selection);
    auto* play = new QShortcut(QKeySequence(Qt::Key_Space), tree_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(play, &QShortcut::activated, this, [this] {
        if (const auto* target = target_at(tree_->currentIndex())) {
            emit play_requested(*target);
        }
    });
    auto* close = new QShortcut(QKeySequence::Delete, tree_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(close, &QShortcut::activated, this, &ExplorerView::close_selected);
    connect(tree_, &QWidget::customContextMenuRequested, this, &ExplorerView::show_menu);
}

const Target* ExplorerView::target_at(const QModelIndex& index) const {
    return model_->target(proxy_->mapToSource(index));
}

// Each file once: a folder and a file in it may both be selected.
std::vector<wq::FileRef> ExplorerView::selected_files() const {
    std::vector<wq::FileRef> files;
    for (const QModelIndex& row : tree_->selectionModel()->selectedRows()) {
        for (const auto file : model_->files(proxy_->mapToSource(row))) {
            if (std::ranges::find(files, file) == files.end()) {
                files.push_back(file);
            }
        }
    }
    return files;
}

// Files, folders of them and the loose .wem: what can be closed together.
bool ExplorerView::is_file_row(const QModelIndex& index) const {
    const Target* target = target_at(index);
    if (!target) {
        return false;
    }
    switch (target->kind) {
        case Target::Kind::Folder:
        case Target::Kind::Bank:
        case Target::Kind::Package:
        case Target::Kind::LooseMedia: return true;
        default: return false;
    }
}

// Several rows are chosen only among files, to close them: an object or a
// part of a file is chosen alone.
void ExplorerView::limit_selection() {
    auto* selection = tree_->selectionModel();
    const auto rows = selection->selectedRows();
    if (rows.size() < 2) {
        return;
    }
    const QModelIndex current = tree_->currentIndex();
    if (!is_file_row(current)) {
        selection->select(current, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        return;
    }
    for (const QModelIndex& row : rows) {
        if (!is_file_row(row)) {
            selection->select(row, QItemSelectionModel::Deselect | QItemSelectionModel::Rows);
        }
    }
}

void ExplorerView::show_menu(const QPoint& at) {
    const auto files = selected_files();
    if (files.empty()) {
        return;
    }
    QMenu menu(this);
    QAction* close =
        menu.addAction(icons::get(QStringLiteral("close")),
                       files.size() == 1 ? tx(Text::ExplorerCloseFile) : tx(Text::ExplorerCloseFiles).arg(files.size()),
                       this, &ExplorerView::close_selected);
    close->setShortcut(QKeySequence::Delete);
    menu.exec(tree_->viewport()->mapToGlobal(at));
}

void ExplorerView::close_selected() {
    const auto files = selected_files();
    if (files.empty()) {
        return;
    }
    if (const auto error = session_.close(files)) {
        QMessageBox::information(this, tx(Text::ExplorerCloseTitle), *error);
    }
}

void ExplorerView::focus_filter() {
    filter_->setFocus(Qt::ShortcutFocusReason);
    filter_->selectAll();
}

void ExplorerView::rebuild() {
    model_->rebuild();
    // Sections stay closed; the fold button or a search opens them.
    apply_filter();
}

void ExplorerView::rebind(const BankReparse& banks) {
    model_->rebind(banks);
}

void ExplorerView::refresh() {
    model_->refresh();
    if (chosen(*show_) == static_cast<int>(ExplorerFilter::Show::Changed)) {
        proxy_->set(filter_->text(), ExplorerFilter::Show::Changed,
                    static_cast<ExplorerFilter::Scope>(chosen(*scope_)));
    }
}

void ExplorerView::refresh_language() {
    const int scroll = tree_->verticalScrollBar()->value();
    model_->refresh_language();
    apply_filter();
    tree_->verticalScrollBar()->setValue(scroll);
}

void ExplorerView::apply_filter() {
    const auto show = static_cast<ExplorerFilter::Show>(chosen(*show_));
    const auto scope = static_cast<ExplorerFilter::Scope>(chosen(*scope_));
    const QString text = filter_->text().trimmed();
    proxy_->set(text, show, scope);
    show_filter_on(filters_, show != ExplorerFilter::Show::All || scope != ExplorerFilter::Scope::Everywhere);
    if (text.size() < 2) {
        return;
    }
    if (scope == ExplorerFilter::Scope::Everywhere) {
        tree_->expandAll();
    } else {
        expand_folders({});
    }
}

// The folders that are shown, at any depth, not the files in them: their
// objects aren't read.
void ExplorerView::expand_folders(const QModelIndex& parent) {
    for (int row = 0; row < proxy_->rowCount(parent); ++row) {
        const QModelIndex index = proxy_->index(row, 0, parent);
        const Target* target = target_at(index);
        if (target && target->kind == Target::Kind::Folder) {
            tree_->expand(index);
            expand_folders(index);
        }
    }
}

void ExplorerView::reveal(const Target& target) {
    const auto source = model_->index_of(target);
    if (!source.isValid()) {
        return;
    }
    if (chosen(*show_) != static_cast<int>(ExplorerFilter::Show::All)) {
        choose(*show_, static_cast<int>(ExplorerFilter::Show::All));
        apply_filter();
    }
    if (!filter_->text().isEmpty()) {
        filter_->clear();
    }
    reveal_row(*tree_, proxy_->mapFromSource(source), QAbstractItemView::PositionAtCenter);
}

void ExplorerView::clear_selection() {
    tree_->selectionModel()->clear();
}

}  // namespace wq::gui
