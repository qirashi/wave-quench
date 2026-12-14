#include "contents_view.h"

#include <QScrollBar>

#include "blocks.h"
#include "card.h"
#include "fnv_dialog.h"
#include "gui_text.h"
#include "item_view.h"
#include "layout_memory.h"
#include "media_actions.h"
#include "media_list_model.h"
#include "object_tree_model.h"
#include "package_model.h"
#include "qt_text.h"
#include "session.h"
#include "structure_actions.h"

#include "core/media.h"
#include "core/variants.h"
#include "icons/icons.h"

#include <wwiser/hierarchy.h>

#include <QCursor>
#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QShortcut>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QTableView>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

namespace wq::gui {
namespace {

enum Page { EmptyPage, TreePage, MediaPage, PackagePage };

constexpr int kExpandedRoots = 24;  // more rows than that stay closed

}  // namespace

ContentsView::ContentsView(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    tree_model_ = new ObjectTreeModel(session_, this);
    media_model_ = new MediaListModel(session_, this);
    package_model_ = new PackageModel(session_, this);
    package_proxy_ = new QSortFilterProxyModel(this);
    package_proxy_->setSourceModel(package_model_);
    package_proxy_->setSortRole(Qt::UserRole);

    empty_ = new QLabel(this);
    empty_->setObjectName(QStringLiteral("muted"));
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setWordWrap(true);

    pages_ = new QStackedWidget(this);
    pages_->addWidget(empty_);
    pages_->addWidget(list_block(make_tree(), pages_));
    media_table_ = make_table(media_model_);
    media_table_->setColumnWidth(MediaListModel::Id, 170);
    media_table_->setColumnWidth(MediaListModel::Size, 100);
    media_table_->setColumnWidth(MediaListModel::Location, 200);
    media_table_->setColumnWidth(MediaListModel::UsedBy, 200);
    remember_columns(media_table_->horizontalHeader(), QStringLiteral("contents-media"));
    column_visibility_menu(media_table_->horizontalHeader(), QStringLiteral("contents-media"));
    pages_->addWidget(list_block(media_table_, pages_));
    package_table_ = make_table(package_proxy_);
    remember_columns(package_table_->horizontalHeader(), QStringLiteral("contents-package"));
    column_visibility_menu(package_table_->horizontalHeader(), QStringLiteral("contents-package"));
    pages_->addWidget(list_block(package_table_, pages_));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(pages_);

    up_ = new QToolButton(this);
    up_->setIcon(icons::get(QStringLiteral("up")));
    up_->setAutoRaise(true);
    localized(up_, Text::ContentsToParent, &QWidget::setToolTip);
    connect(up_, &QToolButton::clicked, this, &ContentsView::go_up);
    title_ = card_title(QString(), this);
    expand_ = new QToolButton(this);
    collapse_ = new QToolButton(this);
    for (auto* button : {expand_, collapse_}) {
        button->setAutoRaise(true);
        button->setCursor(Qt::PointingHandCursor);
    }
    expand_->setIcon(icons::get(QStringLiteral("chevron-down")));
    localized(expand_, Text::ButtonsExpandAllRows, &QWidget::setToolTip);
    collapse_->setIcon(icons::get(QStringLiteral("chevron-up")));
    localized(collapse_, Text::ButtonsCollapseAllRows, &QWidget::setToolTip);
    connect(expand_, &QToolButton::clicked, tree_, &QTreeView::expandAll);
    connect(collapse_, &QToolButton::clicked, tree_, &QTreeView::collapseAll);

    connect(media_model_, &MediaListModel::media_dropped, this, [this](std::int64_t id, const QString& file) {
        media_actions::replace_with(this, session_, id, file, media_actions::shown_in(session_, target_.bank));
    });
    // After the drop is over: the menu waits for a choice and an edit may
    // parse the bank again, rebuilding this view.
    connect(tree_model_, &ObjectTreeModel::sounds_dropped, this,
            [this](const wwiser::Object* object, qint64 media, const QStringList& files) {
                const QPoint at = QCursor::pos();
                QTimer::singleShot(0, this, [this, object, media, files, at] {
                    structure_actions::dropped(this, session_, object,
                                               media != 0 ? std::optional<std::int64_t>(media) : std::nullopt, files,
                                               at);
                });
            });
    // The same way: a Switch container asks which switch plays the child.
    connect(tree_model_, &ObjectTreeModel::child_dropped, this,
            [this](const wwiser::Object* child, const wwiser::Object* to) {
                const QPoint at = QCursor::pos();
                const auto shown = target_.kind == Target::Kind::Object
                                       ? wwiser::Hierarchy::id(*target_.object).value_or(0)
                                       : wwiser::Hierarchy::id(*to).value_or(0);
                QTimer::singleShot(0, this, [this, child, to, shown, at] {
                    structure_actions::move_child(this, session_, *child, *to, shown, at);
                });
            });
    show_target(Target{});
}

QList<QWidget*> ContentsView::title_widgets() {
    auto* hint = localized(new QLabel(this), Text::ContentsSpaceToListenDoubleClickTo);
    hint->setObjectName(QStringLiteral("muted"));
    hint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);  // cut, not widening the window
    return {up_, title_, nullptr, hint, expand_, collapse_};
}

QTreeView* ContentsView::make_tree() {
    tree_ = new QTreeView(this);
    tree_->setModel(tree_model_);
    tree_->setUniformRowHeights(true);
    tree_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree_->setExpandsOnDoubleClick(false);
    tree_->setAcceptDrops(true);
    tree_->setDragEnabled(true);
    tree_->setDragDropMode(QAbstractItemView::DragDrop);
    tree_->setDefaultDropAction(Qt::MoveAction);
    tree_->setDragDropOverwriteMode(true);
    tree_->setDropIndicatorShown(true);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->header()->setStretchLastSection(true);
    tree_->setColumnWidth(ObjectTreeModel::Name, 280);
    tree_->setColumnWidth(ObjectTreeModel::Kind, 150);
    tree_->setColumnWidth(ObjectTreeModel::Id, 95);
    tree_->setColumnWidth(ObjectTreeModel::Media, 170);
    tree_->setColumnWidth(ObjectTreeModel::Size, 90);
    remember_columns(tree_->header(), QStringLiteral("contents-objects"));
    column_visibility_menu(tree_->header(), QStringLiteral("contents-objects"));

    connect(tree_->selectionModel(), &QItemSelectionModel::currentChanged, this, &ContentsView::row_clicked);
    connect(tree_, &QTreeView::doubleClicked, this, [this](const QModelIndex& index) {
        if (const auto target = row_target(index)) {
            emit target->kind == Target::Kind::Object ? opened(*target) : play_requested(*target);
        }
    });
    connect(tree_, &QWidget::customContextMenuRequested, this, &ContentsView::context_menu);
    auto* play = new QShortcut(QKeySequence(Qt::Key_Space), tree_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(play, &QShortcut::activated, this, [this] {
        if (const auto target = row_target(current_index())) {
            emit play_requested(*target);
        }
    });
    return tree_;
}

QTableView* ContentsView::make_table(QAbstractItemModel* model) {
    auto* table = new QTableView(this);
    table->setModel(model);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setSortingEnabled(true);
    table->sortByColumn(-1, Qt::AscendingOrder);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(fontMetrics().height() + 10);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->horizontalHeader()->setStretchLastSection(true);
    table->setShowGrid(false);
    table->setAcceptDrops(true);
    table->setDragDropMode(QAbstractItemView::DropOnly);
    table->setDragDropOverwriteMode(true);
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    table->setColumnWidth(0, 150);
    table->setColumnWidth(1, 220);

    connect(table->selectionModel(), &QItemSelectionModel::currentChanged, this, &ContentsView::row_clicked);
    connect(table, &QTableView::doubleClicked, this, [this](const QModelIndex& index) {
        if (const auto target = row_target(index)) {
            if (target->kind == Target::Kind::PackageEntry && target->table == wwiser::PackageTable::Banks) {
                open_bank(*target);
            } else {
                emit play_requested(*target);
            }
        }
    });
    connect(table, &QWidget::customContextMenuRequested, this, &ContentsView::context_menu);
    auto* play = new QShortcut(QKeySequence(Qt::Key_Space), table, nullptr, nullptr, Qt::WidgetShortcut);
    connect(play, &QShortcut::activated, this, [this] {
        if (const auto target = row_target(current_index())) {
            emit play_requested(*target);
        }
    });
    return table;
}

void ContentsView::reveal(const Target& target) {
    if (auto* view = current_view()) {
        const auto index = find_row(*view->model(), [&](const QModelIndex& row) { return row_target(row) == target; });
        if (view == tree_) {
            reveal_row(*tree_, index);
        } else {
            reveal_row(*view, index);
        }
    }
}

QAbstractItemView* ContentsView::current_view() const {
    switch (pages_->currentIndex()) {
        case TreePage: return tree_;
        case MediaPage: return media_table_;
        case PackagePage: return package_table_;
        default: return nullptr;
    }
}

QModelIndex ContentsView::current_index() const {
    const auto* view = current_view();
    return view ? view->currentIndex() : QModelIndex();
}

std::optional<Target> ContentsView::row_target(const QModelIndex& index) const {
    if (!index.isValid()) {
        return std::nullopt;
    }
    if (index.model() == tree_model_) {
        const auto* node = tree_model_->node(index);
        if (!node) {
            return std::nullopt;
        }
        return node->media ? Target::of_media(node->media->source_id, target_.bank) : Target::of_object(*node->object);
    }
    if (index.model() == media_model_) {
        const auto* location = media_model_->location(index);
        return location ? std::optional(Target::of_media(location->id, target_.bank)) : std::nullopt;
    }
    const auto* entry = package_model_->entry(package_proxy_->mapToSource(index));
    if (!entry || !package_model_->package()) {
        return std::nullopt;
    }
    Target target;
    target.kind = Target::Kind::PackageEntry;
    target.package = *package_model_->package();
    target.table = package_model_->table();
    target.entry = *entry;
    return target;
}

// A bank of a package: the open bank, or the bank opened from the package.
void ContentsView::open_bank(const Target& entry) {
    const auto& workspace = session_.workspace();
    if (const auto bank = workspace.packed_bank(entry.package, *entry.entry)) {
        Target target;
        target.kind = Target::Kind::Bank;
        target.bank = workspace.banks()[*bank].root.get();
        emit opened(target);
        return;
    }
    const std::vector<wwiser::PackageEntry> entries{*entry.entry};
    session_.open_packed_banks(entry.package, entries);
}

void ContentsView::row_clicked(const QModelIndex& index) {
    if (const auto target = row_target(index)) {
        emit selected(*target);
    }
}

void ContentsView::show_target(const Target& target) {
    if (target.kind == Target::Kind::Media || target.kind == Target::Kind::PackageEntry) {
        return;  // Keep the target of the page that is actually displayed.
    }
    const auto& workspace = session_.workspace();
    target_ = target;
    int page = EmptyPage;
    switch (target.kind) {
        case Target::Kind::Object: {
            tree_model_->set_roots(wq::event_children(workspace.hierarchy(), {target.object, std::nullopt}));
            page = TreePage;
            break;
        }
        case Target::Kind::Category: {
            std::vector<wq::EventNode> roots;
            for (const auto* object : top_objects(workspace.hierarchy(), *target.bank, target.category)) {
                roots.push_back({object, std::nullopt});
            }
            tree_model_->set_roots(std::move(roots));
            page = TreePage;
            break;
        }
        case Target::Kind::Bank:
        case Target::Kind::BankMedia: {
            const auto index = workspace.bank_index(*target.bank);
            media_model_->set_media(index ? workspace.file_media({wq::FileKind::Bank, *index})
                                          : std::vector<wq::MediaLocation>{});
            page = MediaPage;
            break;
        }
        case Target::Kind::BankStreamed: {
            // Copies outside the bank: in packages (each language) and loose files.
            const auto ids = wq::streamed_media(*target.bank);
            const wq::FileRef bank{wq::FileKind::Bank, workspace.bank_index(*target.bank).value_or(0)};
            std::vector<wq::MediaLocation> media;
            std::size_t found = 0;
            for (const auto id : ids) {
                bool any = false;
                for (const auto& location : workspace.locate_media(id)) {
                    if (location.file != bank) {
                        media.push_back(location);
                        any = true;
                    }
                }
                found += any ? 1 : 0;
            }
            streamed_found_ = found;
            streamed_total_ = ids.size();
            media_model_->set_media(std::move(media));
            page = MediaPage;
            break;
        }
        case Target::Kind::LooseMedia: {
            std::vector<wq::MediaLocation> media;
            for (std::size_t i = 0; i < workspace.media_files().size(); ++i) {
                const auto& file = workspace.media_files()[i];
                media.push_back({{wq::FileKind::Media, i}, file.id, 0, static_cast<std::size_t>(file.size), false});
            }
            media_model_->set_media(std::move(media));
            page = MediaPage;
            break;
        }
        case Target::Kind::Package:
        case Target::Kind::PackageTable: {
            const auto table = target.kind == Target::Kind::Package ? wwiser::PackageTable::Sounds : target.table;
            package_model_->show(target.package, table);
            package_table_->sortByColumn(-1, Qt::AscendingOrder);
            page = PackagePage;
            break;
        }
        case Target::Kind::Media:
        case Target::Kind::PackageEntry: return;  // a row of the contents: they stay
        case Target::Kind::None:
        case Target::Kind::Folder: break;
    }
    if (page == TreePage && tree_model_->rowCount() <= kExpandedRoots) {
        tree_->expandToDepth(3);  // down to the .wem of a sound under an action
    }
    pages_->setCurrentIndex(page);
    update_title();
    expand_->setVisible(page == TreePage);
    collapse_->setVisible(page == TreePage);
    up_->setVisible(target.kind == Target::Kind::Object || target.kind == Target::Kind::Category ||
                    target.kind == Target::Kind::BankMedia || target.kind == Target::Kind::BankStreamed);
}

void ContentsView::update_title() {
    const auto& workspace = session_.workspace();
    const auto& target = target_;
    QString title;
    switch (target.kind) {
        case Target::Kind::Object: title = object_title(*target.object); break;
        case Target::Kind::Category:
            title = QStringLiteral("%1 · %2").arg(category_title(target.category), qs(target.bank->filename()));
            break;
        case Target::Kind::Bank:
        case Target::Kind::BankMedia: title = tx(Text::ContentsMediaWem).arg(qs(target.bank->filename())); break;
        case Target::Kind::BankStreamed:
            title = tx(Text::ContentsStreamedWemOfOpen)
                        .arg(qs(target.bank->filename()))
                        .arg(streamed_found_)
                        .arg(streamed_total_);
            break;
        case Target::Kind::LooseMedia: title = tx(Text::CommonLooseWem); break;
        case Target::Kind::Package:
        case Target::Kind::PackageTable: title = qs(workspace.packages()[target.package].input.file.filename()); break;
        case Target::Kind::Folder: title = target.title; break;
        case Target::Kind::None:
        case Target::Kind::Media:
        case Target::Kind::PackageEntry: break;
    }
    empty_->setText(
        tx(workspace.empty() ? Text::CommonOpenBanksPackagesOrTheGame : Text::ContentsSelectABankCategoryOrObject));
    title_->setText(title.isEmpty() ? tx(Text::ContentsContents) : tx(Text::ContentsContentsOf).arg(title));
}

void ContentsView::rebuild() {
    tree_model_->clear();
    media_model_->set_media({});
    package_model_->show(std::nullopt, wwiser::PackageTable::Sounds);
    show_target(Target{});
}

void ContentsView::refresh() {
    tree_model_->refresh();
    media_model_->refresh();
    package_model_->refresh();
}

void ContentsView::refresh_language() {
    const Target target = target_;
    const int tree_scroll = tree_->verticalScrollBar()->value();
    const int media_scroll = media_table_->verticalScrollBar()->value();
    const int package_scroll = package_table_->verticalScrollBar()->value();
    show_target(target);
    tree_->verticalScrollBar()->setValue(tree_scroll);
    media_table_->verticalScrollBar()->setValue(media_scroll);
    package_table_->verticalScrollBar()->setValue(package_scroll);
}

void ContentsView::go_up() {
    Target up;
    const auto& hierarchy = session_.workspace().hierarchy();
    if (target_.kind == Target::Kind::Object) {
        const auto* parent = hierarchy.parent(*target_.object);
        if (parent && !is_top(hierarchy, *target_.object)) {
            up = Target::of_object(*parent);
        } else {
            up.kind = Target::Kind::Category;
            up.bank = &target_.object->root();
            up.category = object_category(*target_.object);
        }
    } else if (target_.bank) {
        up.kind = Target::Kind::Bank;
        up.bank = target_.bank;
    }
    if (up.kind != Target::Kind::None) {
        emit opened(up);
    }
}

// Sounds of a Random/Sequence, Switch or Blend container: queued, as an
// edit parses the bank again and rebuilds this view.
void ContentsView::add_structure_actions(QMenu& menu, const wwiser::Object& object) {
    if (wq::takes_sounds(object)) {
        menu.addSeparator();
        menu.addAction(
            icons::get(QStringLiteral("add")), structure_actions::add_text(object), this,
            [this, &object] { structure_actions::add_sounds(this, session_, object); }, Qt::QueuedConnection);
        if (!structure_actions::container_media(object).empty()) {
            menu.addAction(icons::get(QStringLiteral("replace")), tx(Text::ContentsReplaceSoundsInOrder), this,
                           [this, &object] { structure_actions::replace_in_order(this, session_, object); });
        }
    }
    if (structure_actions::sound_container(session_, object)) {
        menu.addSeparator();
        menu.addAction(
            icons::get(QStringLiteral("delete")), tx(Text::CommonRemoveFromContainer), this,
            [this, &object] { structure_actions::remove_sound(this, session_, object); }, Qt::QueuedConnection);
    }
}

void ContentsView::context_menu(const QPoint& position) {
    auto* view = qobject_cast<QAbstractItemView*>(sender());
    const auto target = view ? row_target(view->indexAt(position)) : std::nullopt;
    if (!target) {
        return;
    }
    const QModelIndex index = view->indexAt(position);
    QMenu menu(this);
    QString target_id;
    if (target->kind == Target::Kind::Object) {
        if (const auto value = object_id(*target->object)) {
            target_id = QString::number(*value);
        }
    } else if (target->kind == Target::Kind::Media) {
        target_id = QString::number(target->media);
    } else if (target->kind == Target::Kind::PackageEntry) {
        target_id = QString::number(target->entry->id);
    }
    if (!target_id.isEmpty()) {
        menu.addAction(tx(Text::ContentsCopyId), this, [target_id] { QApplication::clipboard()->setText(target_id); });
        if (target->kind == Target::Kind::Object) {
            menu.addAction(tx(Text::FnvFind), this, [this, target_id] { show_fnv_dialog(this, session_, target_id); });
        }
    }
    std::optional<std::int64_t> media;
    if (target->kind == Target::Kind::Media) {
        media = target->media;
    } else if (index.model() == tree_model_) {
        media = tree_model_->media_id(index);
    }
    if (target->kind == Target::Kind::Object) {
        menu.addAction(object_icon(*target->object), tx(Text::CommonOpen), this,
                       [this, t = *target] { emit opened(t); });
    }
    if (media || target->kind == Target::Kind::PackageEntry) {
        menu.addAction(icons::get(QStringLiteral("play")), tx(Text::ContentsListenSpace), this,
                       [this, t = *target] { emit play_requested(t); });
    }
    if (target->kind == Target::Kind::PackageEntry && target->table == wwiser::PackageTable::Sounds) {
        const auto id = static_cast<std::int64_t>(target->entry->id);
        const auto language = target->entry->language_id;
        menu.addAction(icons::get(QStringLiteral("replace")), tx(Text::ContentsReplaceTheWemOfThisLanguage), this,
                       [this, id, language] { media_actions::replace(this, session_, id, {language, std::nullopt}); });
    } else if (media) {
        const auto id = *media;
        menu.addAction(icons::get(QStringLiteral("replace")), tx(Text::CommonReplaceWem), this,
                       [this, id, scope = media_actions::shown_in(session_, target->bank)] {
                           media_actions::replace(this, session_, id, scope);
                       });
        const auto* row_copy = index.model() == media_model_ ? media_model_->location(index) : nullptr;
        const auto copy = row_copy && !row_copy->prefetch ? std::optional(*row_copy) : std::nullopt;
        menu.addAction(icons::get(QStringLiteral("extract")), tx(Text::ContentsExtractSound), this, [this, id, copy] {
            if (copy) {
                media_actions::extract(this, session_, *copy);
            } else {
                media_actions::extract(this, session_, id);
            }
        });
        if (session_.workspace().media_changed(id)) {
            menu.addAction(icons::get(QStringLiteral("undo")), tx(Text::CommonRestoreOriginal), this,
                           [this, id] { media_actions::revert(session_, id); });
        }
    }
    if (target->kind == Target::Kind::Object) {
        add_structure_actions(menu, *target->object);
        const auto ids = tree_model_->media_below(index);
        if (!ids.empty()) {
            const QString name = object_title(*target->object);
            menu.addAction(icons::get(QStringLiteral("extract")), tx(Text::CommonExtractSounds).arg(ids.size()), this,
                           [this, ids, name] { media_actions::extract_all(this, session_, ids, name); });
        }
    }
    if (target->kind == Target::Kind::PackageEntry) {
        std::vector<wwiser::PackageEntry> entries;
        auto* selection = package_table_->selectionModel();
        if (selection->isSelected(index)) {
            for (const QModelIndex& row : selection->selectedRows()) {
                if (const auto* entry = package_model_->entry(package_proxy_->mapToSource(row))) {
                    entries.push_back(*entry);
                }
            }
        } else {
            entries.push_back(*target->entry);
        }
        const auto package = target->package;
        if (target->table == wwiser::PackageTable::Banks) {
            std::vector<wwiser::PackageEntry> closed;
            for (const auto& entry : entries) {
                if (!session_.workspace().packed_bank(package, entry)) {
                    closed.push_back(entry);
                }
            }
            if (!closed.empty()) {
                menu.addAction(
                    icons::get(QStringLiteral("open")),
                    closed.size() == 1 ? tx(Text::PackageOpenBank) : tx(Text::PackageOpenBanks).arg(closed.size()),
                    this, [this, package, closed] { session_.open_packed_banks(package, closed); });
            }
        }
        const QString label = target->table == wwiser::PackageTable::Sounds && entries.size() == 1
                                  ? tx(Text::ContentsExtractSound)
                                  : tx(Text::ContentsExtractSelected).arg(entries.size());
        menu.addAction(icons::get(QStringLiteral("extract")), label, this,
                       [this, package, entries] { media_actions::extract_entries(this, session_, package, entries); });
    }
    if (!menu.isEmpty()) {
        menu.exec(view->viewport()->mapToGlobal(position));
    }
}

}  // namespace wq::gui
