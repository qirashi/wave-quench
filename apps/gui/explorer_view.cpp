#include "explorer_view.hpp"

#include "blocks.hpp"
#include "explorer_model.hpp"
#include "icons.hpp"
#include "session.hpp"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QShortcut>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QTabBar>
#include <QTreeView>
#include <QVBoxLayout>

namespace wwgui {
namespace {

constexpr int kBanks = 0;
constexpr int kPackages = 1;
constexpr int kOpenAtOnce = 8;

}  // namespace

ExplorerView::ExplorerView(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    tabs_ = new QTabBar(this);
    tabs_->setDrawBase(false);
    tabs_->setExpanding(false);
    tabs_->addTab(icons::get(QStringLiteral("library")), tr("Банки"));
    tabs_->addTab(icons::get(QStringLiteral("package")), tr("Пакеты"));

    filter_ = new QLineEdit(this);
    filter_->setPlaceholderText(tr("Фильтр по имени или ID"));
    filter_->setClearButtonEnabled(true);
    filter_->addAction(icons::get(QStringLiteral("search")), QLineEdit::LeadingPosition);

    pages_ = new QStackedWidget(this);
    for (int page : {kBanks, kPackages}) {
        pages_->addWidget(list_block(make_tree(page), pages_));
    }

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(tabs_);
    layout->addWidget(filter_);
    layout->addWidget(pages_, 1);

    connect(tabs_, &QTabBar::currentChanged, this, [this](int page) {
        pages_->setCurrentIndex(page);
        current_changed(page, current_tree()->currentIndex());
    });
    connect(filter_, &QLineEdit::textChanged, this, &ExplorerView::apply_filter);
}

QTreeView* ExplorerView::make_tree(int page) {
    const auto mode = page == kBanks ? ExplorerModel::Mode::Banks : ExplorerModel::Mode::Packages;
    auto* model = new ExplorerModel(session_, mode, this);
    auto* proxy = new QSortFilterProxyModel(this);
    proxy->setSourceModel(model);
    proxy->setFilterRole(ExplorerModel::SearchRole);
    proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    proxy->setRecursiveFilteringEnabled(true);

    auto* tree = new QTreeView(this);
    tree->setModel(proxy);
    tree->setHeaderHidden(true);
    tree->setUniformRowHeights(true);
    tree->setIndentation(14);
    tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(ExplorerModel::Name, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(ExplorerModel::Count, QHeaderView::ResizeToContents);

    connect(tree->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this, page](const QModelIndex& index) { current_changed(page, index); });
    auto* play = new QShortcut(QKeySequence(Qt::Key_Space), tree, nullptr, nullptr, Qt::WidgetShortcut);
    connect(play, &QShortcut::activated, this, [this, tree, page] {
        const auto* target = models_[page]->target(proxies_[page]->mapToSource(tree->currentIndex()));
        if (target) {
            emit play_requested(*target);
        }
    });

    models_[page] = model;
    proxies_[page] = proxy;
    trees_[page] = tree;
    return tree;
}

QTreeView* ExplorerView::current_tree() const {
    return trees_[static_cast<std::size_t>(std::max(0, tabs_->currentIndex()))];
}

// The index is of the tree of that page, the tab shown or not.
void ExplorerView::current_changed(int page, const QModelIndex& index) {
    if (const auto* target = models_[page]->target(proxies_[page]->mapToSource(index))) {
        emit selected(*target);
    }
}

void ExplorerView::rebuild() {
    for (std::size_t page = 0; page < models_.size(); ++page) {
        models_[page]->rebuild();
        // A few banks (or folders, packages) are open at once; many stay closed.
        if (proxies_[page]->rowCount() <= kOpenAtOnce) {
            trees_[page]->expandToDepth(0);
        }
    }
    // A folder of packages only: the packages tab.
    const auto& workspace = session_.workspace();
    if (workspace.banks().empty() && !workspace.packages().empty()) {
        tabs_->setCurrentIndex(kPackages);
    } else if (!workspace.banks().empty()) {
        tabs_->setCurrentIndex(kBanks);
    }
    tabs_->setTabText(kBanks, workspace.banks().empty() ? tr("Банки")
                                                        : tr("Банки  %1").arg(workspace.banks().size()));
    tabs_->setTabText(kPackages, workspace.packages().empty() ? tr("Пакеты")
                                                              : tr("Пакеты  %1").arg(workspace.packages().size()));
    apply_filter(filter_->text());
}

void ExplorerView::refresh() {
    for (auto* model : models_) {
        model->refresh();
    }
}

void ExplorerView::apply_filter(const QString& text) {
    for (std::size_t page = 0; page < proxies_.size(); ++page) {
        proxies_[page]->setFilterFixedString(text.trimmed());
        if (text.trimmed().size() >= 2) {
            trees_[page]->expandAll();
        }
    }
}

void ExplorerView::reveal(const wwiser::Object& object) {
    const QModelIndex source = models_[kBanks]->index_of(object);
    if (!source.isValid()) {
        return;
    }
    if (!filter_->text().isEmpty()) {
        filter_->clear();
    }
    tabs_->setCurrentIndex(kBanks);
    const QModelIndex index = proxies_[kBanks]->mapFromSource(source);
    auto* tree = trees_[kBanks];
    const QSignalBlocker block(tree->selectionModel());
    for (QModelIndex up = index.parent(); up.isValid(); up = up.parent()) {
        tree->expand(up);
    }
    tree->setCurrentIndex(index);
    tree->scrollTo(index, QAbstractItemView::PositionAtCenter);
}

}  // namespace wwgui
