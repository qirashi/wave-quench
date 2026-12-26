#include "events_list.h"

#include "bank_reparse.h"

#include "application.h"
#include "blocks.h"
#include "buttons.h"
#include "gui_text.h"
#include "input_place.h"
#include "item_view.h"
#include "object_kinds.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "core/event_groups.h"
#include "core/node_text.h"
#include "icons/icons.h"

#include <QActionGroup>
#include <QCollator>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QPersistentModelIndex>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <QDir>

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace wq::gui {

// An event of the list: its copies in several banks are one row.
struct EventRow {
    const wwiser::Object* event = nullptr;  // the copy of the first bank
    QString title;
    std::vector<std::size_t> banks;
};

namespace {

constexpr int kEventRole = Qt::UserRole + 1;  // the event, as quintptr; none on folder rows
constexpr int kSearchRole = Qt::UserRole + 2;
const QString kGroupingKey = QStringLiteral("events/grouping");
constexpr int kDefaultGrouping = static_cast<int>(EventsList::Grouping::None);

// The title of each bank's section: the file name, with its folder when banks
// of other folders have the same name ("voiceover_crew.bnk · ru").
std::vector<QString> bank_titles(const wq::Workspace& workspace) {
    std::map<QString, int> uses;
    for (const auto& bank : workspace.banks()) {
        ++uses[bank_title(*bank.root).toLower()];
    }
    std::vector<QString> titles;
    for (const auto& bank : workspace.banks()) {
        QString title = bank_title(*bank.root);
        if (uses[title.toLower()] > 1) {
            title += QStringLiteral(" · ") + input_place(bank.input).join(QLatin1Char('/'));
        }
        titles.push_back(title);
    }
    return titles;
}

// The events of every bank, the copies of one event (by its id) merged.
std::vector<EventRow> merged_events(const wq::Workspace& workspace) {
    std::vector<EventRow> rows;
    std::unordered_map<std::int64_t, std::size_t> by_id;
    for (const auto* event : workspace.hierarchy().events()) {
        const auto bank = workspace.bank_index(event->root()).value_or(0);
        const auto id = object_id(*event);
        if (id) {
            if (const auto found = by_id.find(*id); found != by_id.end()) {
                rows[found->second].banks.push_back(bank);
                continue;
            }
            by_id.emplace(*id, rows.size());
        }
        rows.push_back({event, object_title(*event), {bank}});
    }
    return rows;
}

// Where the Wwise project kept the event, from SoundbanksInfo; empty if unknown.
std::string object_path(const wq::Workspace& workspace, const wwiser::Object& event) {
    const auto* names = workspace.names();
    const auto id = object_id(event);
    return names && id ? std::string(names->object_path(*id)) : std::string();
}

bool has_object_paths(const wq::Workspace& workspace, const std::vector<EventRow>& rows) {
    return std::ranges::any_of(rows, [&](const EventRow& row) { return !object_path(workspace, *row.event).empty(); });
}

std::vector<FolderPath> folders_of(const wq::Workspace& workspace, const std::vector<EventRow>& rows,
                                   EventsList::Grouping grouping) {
    if (grouping == EventsList::Grouping::Name) {
        std::vector<std::string> names;
        names.reserve(rows.size());
        for (const auto& row : rows) {
            names.push_back(wq::object_name(*row.event));
        }
        return folders_by_name(names);
    }
    std::vector<FolderPath> folders(rows.size());
    if (grouping == EventsList::Grouping::WwiseFolders) {
        for (std::size_t i = 0; i < rows.size(); ++i) {
            folders[i] = folders_of_object_path(object_path(workspace, *rows[i].event));
        }
    }
    return folders;
}

// The folders of the list as a tree, before they become rows.
struct Folder {
    QString title;
    std::map<QString, std::unique_ptr<Folder>> folders;  // by the title in lower case
    std::vector<std::size_t> rows;

    Folder& child(const QString& name) {
        auto& slot = folders[name.toLower()];
        if (!slot) {
            slot = std::make_unique<Folder>();
            slot->title = name;
        }
        return *slot;
    }
};

QCollator natural_order() {
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    return collator;
}

QStandardItem* count_item(const QString& text = {}) {
    auto* count = new QStandardItem(text);
    count->setForeground(colors::muted());
    count->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return count;
}

QString seconds_text(double seconds) {
    return QString::number(seconds, 'f', 2);
}

// "3.24 s", "0.50–3.24 s", "∞"; nothing when the report doesn't know.
QString duration_text(const std::optional<wwiser::InfoDuration>& duration) {
    if (!duration) {
        return {};
    }
    const auto& [type, min, max] = *duration;
    if (type == wwiser::InfoDurationType::Infinite) {
        return QStringLiteral("∞");
    }
    if (!min || !max || (type != wwiser::InfoDurationType::OneShot && type != wwiser::InfoDurationType::Mixed)) {
        return {};
    }
    const QString length = *min == *max ? seconds_text(*max) : QString();
    if (type == wwiser::InfoDurationType::Mixed) {
        return tx(Text::EventsListSecondsOrEndless).arg(length.isEmpty() ? seconds_text(*max) : length);
    }
    return length.isEmpty() ? tx(Text::EventsListSecondsRange).arg(seconds_text(*min), seconds_text(*max))
                            : tx(Text::EventsListSeconds).arg(length);
}

QStandardItem* folder_item(const QString& title) {
    return new QStandardItem(icons::get(QStringLiteral("folder"), colors::muted), title);
}

QStandardItem* bank_item(const wq::Workspace& workspace, std::size_t bank, const QString& title) {
    auto* item = new QStandardItem(bank_icon(), title);
    item->setToolTip(QDir::toNativeSeparators(qs(workspace.banks()[bank].input.file)));
    item->setForeground(colors::muted());
    QFont font = item->font();
    font.setBold(true);
    item->setFont(font);
    return item;
}

// The event of a row, whichever of its cells `index` is.
const wwiser::Object* event_of(const QModelIndex& index) {
    return reinterpret_cast<const wwiser::Object*>(index.siblingAtColumn(0).data(kEventRole).value<quintptr>());
}

// Calls `visit` with the row of each event under `parent`, at any depth.
template <class Visit>
void for_each_event(const QStandardItem& parent, Visit&& visit) {
    for (int row = 0; row < parent.rowCount(); ++row) {
        QStandardItem* item = parent.child(row);
        if (event_of(item->index())) {
            visit(*item);
        } else {
            for_each_event(*item, visit);
        }
    }
}

}  // namespace

// Events by name or id and the chosen kind; folders are shown with their
// events, with the number of them that is shown.
class EventsFilter final : public QSortFilterProxyModel {
public:
    enum class Choice : std::uint8_t { All, WithMedia, Changed };  // in the order of the menu

    EventsFilter(const std::unordered_map<const wwiser::Object*, std::vector<std::int64_t>>& media,
                 const std::unordered_set<std::int64_t>& changed_media, QObject* parent)
        : QSortFilterProxyModel(parent), media_(media), changed_media_(changed_media) {
        setRecursiveFilteringEnabled(true);
    }

    void set(const QString& text, Choice choice) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        beginFilterChange();
#endif
        text_ = text.trimmed();
        choice_ = choice;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
        invalidateRowsFilter();
#endif
        count();
    }

    std::size_t shown() const noexcept { return shown_; }

    QVariant data(const QModelIndex& index, int role) const override {
        if (index.column() == 1 && role == Qt::DisplayRole) {
            const QModelIndex name = mapToSource(index.siblingAtColumn(0));
            if (!event_of(name)) {
                return QString::number(counts_.value(name));
            }
        }
        return QSortFilterProxyModel::data(index, role);
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override {
        const QModelIndex index = sourceModel()->index(row, 0, parent);
        const auto* event = event_of(index);
        if (!event) {
            return false;  // a folder: shown when one of its events is
        }
        const auto found = media_.find(event);
        const bool has_media = found != media_.end() && !found->second.empty();
        if (choice_ == Choice::WithMedia && !has_media) {
            return false;
        }
        if (choice_ == Choice::Changed && (!has_media || std::ranges::none_of(found->second, [this](std::int64_t id) {
                return changed_media_.contains(id);
            }))) {
            return false;
        }
        return text_.isEmpty() || index.data(kSearchRole).toString().contains(text_, Qt::CaseInsensitive);
    }

private:
    // The shown events of each folder, and of the whole list.
    void count() {
        counts_.clear();
        shown_ = count_under({});
    }

    std::size_t count_under(const QModelIndex& parent) {
        std::size_t total = 0;
        for (int row = 0; row < rowCount(parent); ++row) {
            const QModelIndex index = this->index(row, 0, parent);
            const QModelIndex source = mapToSource(index);
            if (event_of(source)) {
                ++total;
                continue;
            }
            const std::size_t inner = count_under(index);
            counts_.insert(source, static_cast<qsizetype>(inner));
            total += inner;
        }
        return total;
    }

    const std::unordered_map<const wwiser::Object*, std::vector<std::int64_t>>& media_;
    const std::unordered_set<std::int64_t>& changed_media_;
    QString text_;
    Choice choice_ = Choice::All;
    QHash<QPersistentModelIndex, qsizetype> counts_;
    std::size_t shown_ = 0;
};

EventsList::EventsList(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    model_ = new QStandardItemModel(this);
    filter_ = new EventsFilter(media_, changed_media_, this);
    filter_->setSourceModel(model_);

    tree_ = new QTreeView(this);
    tree_->setModel(filter_);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    tree_->setIndentation(12);
    tree_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->header()->setStretchLastSection(false);

    search_ = new QLineEdit(this);
    localized(search_, Text::CommonFilterByNameOrID, &QLineEdit::setPlaceholderText);
    search_->setClearButtonEnabled(true);
    search_->addAction(icons::get(QStringLiteral("search")), QLineEdit::LeadingPosition);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    auto* search_row = new QHBoxLayout;
    search_row->setSpacing(4);
    search_row->addWidget(search_, 1);
    search_row->addWidget(make_filter_button());
    fold_ = fold_button(tree_, this);
    fold_->setEnabled(false);
    search_row->addWidget(fold_);
    layout->addLayout(search_row);
    layout->addWidget(list_block(tree_, this), 1);

    connect(search_, &QLineEdit::textChanged, this, &EventsList::apply_filter);
    connect(tree_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& index) {
        if (const auto* event = event_at(index)) {
            emit selected(Target::of_object(*event));
        }
    });
    auto* play = new QShortcut(QKeySequence(Qt::Key_Space), tree_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(play, &QShortcut::activated, this, [this] {
        if (const auto* event = event_at(tree_->currentIndex())) {
            emit play_requested(Target::of_object(*event));
        }
    });
}

EventsList::~EventsList() = default;

QToolButton* EventsList::make_filter_button() {
    auto* menu = new QMenu(this);
    show_ = add_choices(*menu, Text::EventsListShow,
                        {Text::EventsListAll, Text::EventsListWithWem, Text::EventsListWithReplacements});
    group_ = add_choices(
        *menu, Text::EventsListGroup,
        {Text::EventsListByWwiseFolders, Text::EventsListByName, Text::EventsListByBank, Text::EventsListNoGroups});
    choose(*group_, settings().value(kGroupingKey, kDefaultGrouping).toInt());
    menu->addSeparator();
    count_ = menu->addAction(QString());
    count_->setEnabled(false);
    filters_ = filter_button(menu, this);

    connect(show_, &QActionGroup::triggered, this, &EventsList::apply_filter);
    connect(group_, &QActionGroup::triggered, this, &EventsList::choose_grouping);
    return filters_;
}

void EventsList::choose_grouping() {
    settings().setValue(kGroupingKey, chosen(*group_));
    rebuild();
}

void EventsList::reveal(const wwiser::Object& object) {
    reveal_row(*tree_, find_row(*filter_, [&](const QModelIndex& index) { return event_of(index) == &object; }));
}

void EventsList::clear_selection() {
    tree_->selectionModel()->clear();
}

const wwiser::Object* EventsList::event_at(const QModelIndex& index) const {
    return event_of(index);
}

// The chosen grouping; Wwise folders only when the reports of the banks have them.
EventsList::Grouping EventsList::grouping(const std::vector<EventRow>& rows) const {
    const int value = settings().value(kGroupingKey, kDefaultGrouping).toInt();
    const auto saved =
        value >= 0 && value <= static_cast<int>(Grouping::None) ? static_cast<Grouping>(value) : Grouping::None;
    const bool has_paths = has_object_paths(session_.workspace(), rows);
    QAction* wwise = group_->actions()[static_cast<int>(Grouping::WwiseFolders)];
    wwise->setEnabled(has_paths);
    wwise->setToolTip(has_paths ? QString() : tx(Text::EventsListNoWwiseFolders));
    const Grouping used = saved == Grouping::WwiseFolders && !has_paths ? Grouping::Name : saved;
    choose(*group_, static_cast<int>(used));
    return used;
}

QStandardItem* EventsList::add_event(QStandardItem& parent, const wwiser::Object& event, const QString& tooltip) {
    media_[&event] = media_ids(session_.workspace().hierarchy(), event);  // for the filters and marks
    auto* item = new QStandardItem(object_icon(event), object_title(event));
    item->setData(QVariant::fromValue(reinterpret_cast<quintptr>(&event)), kEventRole);
    const auto id = object_id(event);
    item->setData(item->text() + QLatin1Char(' ') + (id ? id_text(*id) : QString()), kSearchRole);
    item->setToolTip(tooltip);
    auto* duration = count_item(duration_text(session_.report_duration(static_cast<std::uint32_t>(id.value_or(0)))));
    if (!duration->text().isEmpty()) {
        duration->setToolTip(tx(Text::EventsListDurationTip));
    }
    parent.appendRow({item, duration});
    return item;
}

void EventsList::rebuild() {
    // Filled apart from the filter: under a recursive filter every added row
    // is checked up to the root, which takes 25 s on 17 thousand events.
    filter_->setSourceModel(nullptr);
    model_->clear();
    media_.clear();
    changed_media_.clear();
    const auto rows = merged_events(session_.workspace());
    total_ = rows.size();
    const Grouping used = grouping(rows);
    fold_->setEnabled(used != Grouping::None);
    if (used == Grouping::Bank) {
        total_ = session_.workspace().hierarchy().events().size();
        add_by_bank();
    } else {
        add_in_folders(rows, used);
    }
    refresh();
    filter_->setSourceModel(model_);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < model_->columnCount(); ++column) {
        tree_->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    apply_filter();
}

// Banks in the order they were opened, events in their bank's order; each
// bank has its own copy of an event.
void EventsList::add_by_bank() {
    const auto& workspace = session_.workspace();
    const auto titles = bank_titles(workspace);
    std::map<std::size_t, QStandardItem*> banks;
    for (const auto* event : workspace.hierarchy().events()) {
        const auto bank = workspace.bank_index(event->root()).value_or(0);
        auto& item = banks[bank];
        if (!item) {
            item = bank_item(workspace, bank, bank < titles.size() ? titles[bank] : qs(event->root().filename()));
        }
        add_event(*item, *event, QString());
    }
    for (auto& [index, bank] : banks) {
        model_->appendRow({bank, count_item()});
    }
}

// Folders first, then events, both in natural order ("map_2" before "map_10").
void EventsList::add_in_folders(const std::vector<EventRow>& rows, Grouping grouping) {
    const auto& workspace = session_.workspace();
    const auto paths = folders_of(workspace, rows, grouping);
    Folder top;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        Folder* folder = &top;
        for (const auto& name : paths[i]) {
            folder = &folder->child(qs(name));
        }
        folder->rows.push_back(i);
    }
    const auto titles = bank_titles(workspace);
    const QCollator order = natural_order();
    const std::function<void(QStandardItem&, Folder&)> add = [&](QStandardItem& parent, Folder& folder) {
        std::vector<Folder*> inner;
        for (auto& [key, child] : folder.folders) {
            inner.push_back(child.get());
        }
        std::ranges::sort(inner, [&](const Folder* a, const Folder* b) { return order(a->title, b->title); });
        for (Folder* child : inner) {
            auto* item = folder_item(child->title);
            parent.appendRow({item, count_item()});
            add(*item, *child);
        }
        std::ranges::sort(folder.rows,
                          [&](std::size_t a, std::size_t b) { return order(rows[a].title, rows[b].title); });
        for (const std::size_t i : folder.rows) {
            QStringList banks;
            for (const std::size_t bank : rows[i].banks) {
                banks << (bank < titles.size() ? titles[bank] : QString());
            }
            add_event(parent, *rows[i].event, tx(Text::EventsListInBanks).arg(banks.join(QStringLiteral(", "))));
        }
    };
    add(*model_->invisibleRootItem(), top);
}

const wwiser::Object* EventsList::updated_event(const wwiser::Object* previous) const {
    if (!previous) return nullptr;
    const auto id = object_id(*previous);
    const wwiser::Object* by_id_match = nullptr;
    const wwiser::Object* exact = nullptr;
    for_each_event(*model_->invisibleRootItem(), [&](QStandardItem& item) {
        const auto* event = event_of(item.index());
        if (event == previous) {
            exact = event;
        } else if (id && object_id(*event) == id) {
            by_id_match = event;
        }
    });
    return exact ? exact : by_id_match;
}

void EventsList::refresh_language() {
    const auto& workspace = session_.workspace();
    const auto rows = merged_events(workspace);
    const auto used = grouping(rows);
    const auto paths = folders_of(workspace, rows, used);
    const auto titles = bank_titles(workspace);
    struct ExpectedBankEvent {
        QString bank_title;
        const wwiser::Object* event;
    };
    std::vector<ExpectedBankEvent> expected_bank_events;
    if (used == Grouping::Bank) {
        std::map<std::size_t, std::vector<const wwiser::Object*>> by_bank;
        for (const auto* event : workspace.hierarchy().events()) {
            by_bank[workspace.bank_index(event->root()).value_or(0)].push_back(event);
        }
        for (const auto& [bank, events] : by_bank) {
            const QString title = bank < titles.size()
                                      ? titles[bank]
                                      : (events.empty() ? QString() : qs(events.front()->root().filename()));
            for (const auto* event : events) {
                expected_bank_events.push_back({title, event});
            }
        }
    }
    std::unordered_map<std::int64_t, std::size_t> by_id;
    std::unordered_map<const wwiser::Object*, std::size_t> by_pointer;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        by_pointer.emplace(rows[i].event, i);
        if (const auto id = object_id(*rows[i].event)) {
            by_id.emplace(*id, i);
        }
    }
    struct Update {
        QStandardItem* item;
        const wwiser::Object* event;
        QString tooltip;
    };
    std::vector<Update> updates;
    bool compatible = true;
    for_each_event(*model_->invisibleRootItem(), [&](QStandardItem& item) {
        const auto* old = event_of(item.index());
        if (used == Grouping::Bank) {
            const std::size_t pos = updates.size();
            if (pos >= expected_bank_events.size() || expected_bank_events[pos].event != old || !item.parent() ||
                item.parent()->text() != expected_bank_events[pos].bank_title || item.text() != object_title(*old)) {
                compatible = false;
                return;
            }
            updates.push_back({&item, old, item.toolTip()});
            return;
        }
        std::optional<std::size_t> index;
        if (const auto id = object_id(*old)) {
            if (const auto it = by_id.find(*id); it != by_id.end()) index = it->second;
        } else if (const auto it = by_pointer.find(old); it != by_pointer.end()) {
            index = it->second;
        }
        if (!index) {
            compatible = false;
            return;
        }
        const auto& row = rows[*index];
        QStringList actual;
        for (auto* parent = item.parent(); parent; parent = parent->parent()) {
            actual.prepend(parent->text());
        }
        QStringList expected;
        for (const auto& name : paths[*index]) expected << qs(name);
        if (actual != expected || item.text() != row.title) compatible = false;
        QStringList banks;
        auto ordered = row.banks;
        std::ranges::sort(ordered);
        for (const auto bank : ordered) banks << (bank < titles.size() ? titles[bank] : QString());
        updates.push_back({&item, row.event, tx(Text::EventsListInBanks).arg(banks.join(QStringLiteral(", ")))});
    });
    const auto current = tree_->currentIndex();
    const auto* selected = event_of(current);
    const auto selected_id = selected ? object_id(*selected) : std::nullopt;
    const int scroll = tree_->verticalScrollBar()->value();
    const QSignalBlocker selection(tree_->selectionModel());
    if (!compatible || updates.size() != (used == Grouping::Bank ? expected_bank_events.size() : rows.size())) {
        QSet<QString> expanded;
        const auto visit = [&](auto&& self, const QModelIndex& parent, QStringList path, bool restore) -> void {
            for (int i = 0; i < filter_->rowCount(parent); ++i) {
                const auto child = filter_->index(i, 0, parent);
                if (event_of(child)) continue;
                auto key = path;
                key << child.data().toString();
                const auto encoded = key.join(QChar(0x1f));
                if (restore) tree_->setExpanded(child, expanded.contains(encoded));
                else if (tree_->isExpanded(child)) expanded.insert(encoded);
                self(self, child, key, restore);
            }
        };
        visit(visit, {}, {}, false);
        rebuild();
        visit(visit, {}, {}, true);
        if (selected) {
            QModelIndex exact_match;
            QModelIndex id_match;
            for_each_event(*model_->invisibleRootItem(), [&](QStandardItem& item) {
                const auto* event = event_of(item.index());
                if (event == selected) {
                    exact_match = item.index();
                } else if (selected_id && object_id(*event) == selected_id) {
                    id_match = item.index();
                }
            });
            const auto target = exact_match.isValid() ? exact_match : id_match;
            if (target.isValid()) {
                const auto proxy = filter_->mapFromSource(target);
                if (proxy.isValid())
                    tree_->setCurrentIndex(proxy);
            }
        }
    } else {
        // Keep the source rows and their persistent indexes. Refilter once after
        // all media dependencies and representative pointers are consistent.
        filter_->setDynamicSortFilter(false);
        media_.clear();
        for (const auto& update : updates) {
            const auto* event = update.event;
            media_[event] = media_ids(workspace.hierarchy(), *event);
            update.item->setData(QVariant::fromValue(reinterpret_cast<quintptr>(event)), kEventRole);
            update.item->setToolTip(update.tooltip);
            const auto id = object_id(*event);
            auto* duration = model_->itemFromIndex(update.item->index().siblingAtColumn(1));
            duration->setText(duration_text(session_.report_duration(static_cast<std::uint32_t>(id.value_or(0)))));
            duration->setToolTip(duration->text().isEmpty() ? QString() : tx(Text::EventsListDurationTip));
            const auto& ids = media_.at(event);
            const bool changed = std::ranges::any_of(ids, [&](std::int64_t media) { return changed_media_.contains(media); });
            update.item->setData(changed ? QVariant(QBrush(colors::modified())) : QVariant(), Qt::ForegroundRole);
        }
        filter_->setDynamicSortFilter(true);
        apply_filter();
    }
    tree_->verticalScrollBar()->setValue(scroll);
}

void EventsList::rebind(const BankReparse& banks) {
    for_each_event(*model_->invisibleRootItem(), [&](QStandardItem& item) {
        const auto* previous = event_of(item.index());
        const auto* event = banks.object(previous);
        if (event != previous) {
            auto media = media_.extract(previous);
            if (media) {
                media.key() = event;
                media_.insert(std::move(media));
            }
            item.setData(QVariant::fromValue(reinterpret_cast<quintptr>(event)), kEventRole);
        }
    });
}

void EventsList::refresh() {
    // Marks of events whose .wem were replaced.
    const auto& workspace = session_.workspace();
    std::unordered_set<std::int64_t> changed_media;
    for (const auto& change : workspace.changes()) {
        if (change.kind == wq::ChangeKind::Media) {
            changed_media.insert(change.location.id);
        }
    }
    if (changed_media == changed_media_) {
        return;
    }
    changed_media_ = std::move(changed_media);
    for_each_event(*model_->invisibleRootItem(), [&](QStandardItem& item) {
        const auto& ids = media_[event_of(item.index())];
        const bool changed = std::ranges::any_of(ids, [&](std::int64_t id) { return changed_media_.contains(id); });
        // QBrush() would be black: without a mark the view's own color is used.
        item.setData(changed ? QVariant(QBrush(colors::modified())) : QVariant(), Qt::ForegroundRole);
    });
    if (filter_->sourceModel() && chosen(*show_) == static_cast<int>(EventsFilter::Choice::Changed)) {
        apply_filter();
    }
}

void EventsList::apply_filter() {
    const auto choice = static_cast<EventsFilter::Choice>(chosen(*show_));
    filter_->set(search_->text(), choice);
    show_filter_on(filters_, choice != EventsFilter::Choice::All);
    count_->setText(tx(Text::EventsListShownOf).arg(filter_->shown()).arg(total_));
    // Folders stay closed, unless a search shows what it found.
    if (fold_->isEnabled() && !search_->text().trimmed().isEmpty()) {
        tree_->expandAll();
    }
}

}  // namespace wq::gui
