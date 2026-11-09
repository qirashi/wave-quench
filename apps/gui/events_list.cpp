#include "events_list.h"

#include "blocks.h"
#include "buttons.h"
#include "gui_text.h"
#include "icons.h"
#include "input_place.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QShortcut>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <algorithm>
#include <map>

namespace wwgui {
namespace {

constexpr int kEventRole = Qt::UserRole + 1;   // the event, as quintptr; none on bank rows
constexpr int kSearchRole = Qt::UserRole + 2;

// The title of each bank's section: the file name, with its folder when banks
// of other folders have the same name ("voiceover_crew.bnk · ru").
std::vector<QString> bank_titles(const wwtools::Workspace& workspace) {
    std::map<QString, int> uses;
    for (const auto& bank : workspace.banks()) {
        ++uses[qs(bank.root->filename()).toLower()];
    }
    std::vector<QString> titles;
    for (const auto& bank : workspace.banks()) {
        QString title = qs(bank.root->filename());
        if (uses[title.toLower()] > 1) {
            title += QStringLiteral(" · ") + input_place(bank.input).join(QLatin1Char('/'));
        }
        titles.push_back(title);
    }
    return titles;
}

}  // namespace

// Events by name or id and the quick choice; banks are shown with their events.
class EventsFilter final : public QSortFilterProxyModel {
public:
    enum class Choice : std::uint8_t { All, WithMedia, Changed };

    EventsFilter(const Session& session, const std::unordered_map<const wwiser::Object*, std::vector<std::int64_t>>& media,
                 QObject* parent)
        : QSortFilterProxyModel(parent), session_(session), media_(media) {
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
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override {
        const QModelIndex index = sourceModel()->index(row, 0, parent);
        const auto* event = reinterpret_cast<const wwiser::Object*>(index.data(kEventRole).value<quintptr>());
        if (!event) {
            return false;  // a bank: shown when one of its events is
        }
        const auto found = media_.find(event);
        const bool has_media = found != media_.end() && !found->second.empty();
        if (choice_ == Choice::WithMedia && !has_media) {
            return false;
        }
        if (choice_ == Choice::Changed &&
            (!has_media || std::ranges::none_of(found->second, [this](std::int64_t id) {
                 return session_.workspace().media_changed(id);
             }))) {
            return false;
        }
        return text_.isEmpty() || index.data(kSearchRole).toString().contains(text_, Qt::CaseInsensitive);
    }

private:
    const Session& session_;
    const std::unordered_map<const wwiser::Object*, std::vector<std::int64_t>>& media_;
    QString text_;
    Choice choice_ = Choice::All;
};

EventsList::EventsList(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    model_ = new QStandardItemModel(this);
    filter_ = new EventsFilter(session_, media_, this);
    filter_->setSourceModel(model_);

    tree_ = new QTreeView(this);
    tree_->setModel(filter_);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    tree_->setIndentation(10);
    tree_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->header()->setStretchLastSection(false);

    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tx(Text::CommonFilterByNameOrID));
    search_->setClearButtonEnabled(true);
    search_->addAction(icons::get(QStringLiteral("search")), QLineEdit::LeadingPosition);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    auto* search_row = new QHBoxLayout;
    search_row->setSpacing(4);
    search_row->addWidget(search_, 1);
    fold_ = fold_button(tree_, this);
    search_row->addWidget(fold_);
    layout->addLayout(search_row);
    layout->addWidget(make_choices());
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

QWidget* EventsList::make_choices() {
    auto* bar = new QWidget(this);
    all_ = chip(tx(Text::EventsListAll), bar);
    with_media_ = chip(tx(Text::EventsListWithWem), bar);
    changed_ = chip(tx(Text::EventsListWithReplacements), bar);
    all_->setChecked(true);
    auto* group = new QButtonGroup(bar);
    for (auto* button : {all_, with_media_, changed_}) {
        group->addButton(button);
    }
    count_ = new QLabel(bar);
    count_->setObjectName(QStringLiteral("muted"));

    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    layout->addWidget(all_);
    layout->addWidget(with_media_);
    layout->addWidget(changed_);
    layout->addStretch();
    layout->addWidget(count_);

    connect(group, &QButtonGroup::buttonClicked, this, &EventsList::apply_filter);
    return bar;
}

const wwiser::Object* EventsList::event_at(const QModelIndex& index) const {
    return reinterpret_cast<const wwiser::Object*>(index.data(kEventRole).value<quintptr>());
}

void EventsList::rebuild() {
    const auto& workspace = session_.workspace();
    const auto& hierarchy = workspace.hierarchy();
    model_->clear();
    media_.clear();
    // Banks in the order they were opened, events in their bank's order.
    std::map<std::size_t, QStandardItem*> banks;
    const auto titles = bank_titles(workspace);
    for (const auto* event : hierarchy.events()) {
        const auto bank_index = workspace.bank_index(event->root()).value_or(0);
        auto& bank = banks[bank_index];
        if (!bank) {
            bank = new QStandardItem(qs(event->root().filename()));
            if (bank_index < titles.size()) {
                bank->setText(titles[bank_index]);
                bank->setToolTip(QDir::toNativeSeparators(qs(workspace.banks()[bank_index].input.file)));
            }
            bank->setSelectable(false);
            bank->setForeground(colors::muted());
            QFont font = bank->font();
            font.setBold(true);
            bank->setFont(font);
            bank->setIcon(bank_icon());
        }
        const auto& ids = media_[event] = media_ids(hierarchy, *event);
        auto* item = new QStandardItem(object_icon(*event), object_title(*event));
        item->setData(QVariant::fromValue(reinterpret_cast<quintptr>(event)), kEventRole);
        const auto id = object_id(*event);
        item->setData(object_title(*event) + QLatin1Char(' ') + (id ? id_text(*id) : QString()), kSearchRole);
        auto* count = new QStandardItem(ids.empty() ? QString() : tx(Text::EventsListWem).arg(ids.size()));
        count->setForeground(colors::muted());
        count->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        bank->appendRow({item, count});
    }
    for (auto& [index, bank] : banks) {
        model_->appendRow({bank, new QStandardItem()});
    }
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    apply_filter();
}

void EventsList::refresh() {
    // Marks of events whose .wem were replaced.
    const auto& workspace = session_.workspace();
    for (int b = 0; b < model_->rowCount(); ++b) {
        auto* bank = model_->item(b);
        for (int row = 0; row < bank->rowCount(); ++row) {
            auto* item = bank->child(row);
            const auto* event = reinterpret_cast<const wwiser::Object*>(item->data(kEventRole).value<quintptr>());
            const auto& ids = media_[event];
            const bool changed = std::ranges::any_of(ids, [&](std::int64_t id) { return workspace.media_changed(id); });
            item->setForeground(changed ? QBrush(colors::modified()) : QBrush());
        }
    }
    if (changed_->isChecked()) {
        apply_filter();
    }
}

void EventsList::apply_filter() {
    const auto choice = changed_->isChecked()      ? EventsFilter::Choice::Changed
                        : with_media_->isChecked() ? EventsFilter::Choice::WithMedia
                                                   : EventsFilter::Choice::All;
    filter_->set(search_->text(), choice);
    // A bank's name over both columns: it has no count of its own.
    for (int row = 0; row < filter_->rowCount(); ++row) {
        tree_->setFirstColumnSpanned(row, QModelIndex(), true);
    }
    // Sections stay closed, unless a search shows what it found.
    if (!search_->text().trimmed().isEmpty()) {
        tree_->expandAll();
    }
    update_count();
}

void EventsList::update_count() {
    int shown = 0;
    for (int b = 0; b < filter_->rowCount(); ++b) {
        shown += filter_->rowCount(filter_->index(b, 0));
    }
    count_->setText(tx(Text::EventsListShownOf).arg(shown).arg(media_.size()));
}

}  // namespace wwgui
