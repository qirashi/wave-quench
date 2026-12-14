#include "search_view.h"

#include "blocks.h"
#include "bus_picker.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "object_kinds.h"
#include "param_names.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"
#include "value_table.h"

#include "core/field_path.h"
#include "core/property_table.h"
#include "icons/icons.h"

#include <wwiser/hierarchy.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDoubleValidator>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QShortcut>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <set>
#include <span>
#include <string>
#include <unordered_map>

namespace wq::gui {
namespace {

enum Column { Name, Value, Kind, Id, Bank };

constexpr int kBankRole = Qt::UserRole + 1;  // index of the bank of the found object
constexpr int kIdRole = Qt::UserRole + 2;
constexpr std::size_t kListedMedia = 3;
constexpr std::size_t kMaxRows = 5000;  // a list of every sound of a big game says nothing and takes long

// A number with the decimal point of the language; a dot typed becomes it.
class NumberValidator final : public QDoubleValidator {
public:
    using QDoubleValidator::QDoubleValidator;

    State validate(QString& input, int& pos) const override {
        input.replace(QLatin1Char('.'), locale().decimalPoint());
        return QDoubleValidator::validate(input, pos);
    }
};

QWidget* page_of(QLayout* layout) {
    auto* page = new QWidget;
    layout->setContentsMargins(0, 0, 0, 0);
    page->setLayout(layout);
    return page;
}

}  // namespace

SearchView::SearchView(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    kind_ = new QComboBox(this);
    for (const Text key : {Text::SearchLoop, Text::CommonBus, Text::SearchStorage, Text::SearchProperty}) {
        add_localized_item(*kind_, key);
    }
    pages_ = new QStackedWidget(this);
    pages_->addWidget(make_loop_page());
    pages_->addWidget(make_bus_page());
    pages_->addWidget(make_storage_page());
    pages_->addWidget(make_property_page());
    pages_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    auto* find = localized(new QPushButton(icons::get(QStringLiteral("search")), QString(), this), Text::SearchFind);
    count_ = new QLabel(this);
    count_->setObjectName(QStringLiteral("muted"));
    count_->setWordWrap(true);

    results_ = new QTreeWidget(this);
    bind_ui_text(results_, [this] {
        results_->setHeaderLabels({tx(Text::CommonName), tx(Text::PropsColumnValue), tx(Text::CommonType),
                                   tx(Text::CommonID), tx(Text::CommonBank)});
    });
    results_->setRootIsDecorated(false);
    results_->setUniformRowHeights(true);
    results_->setSortingEnabled(true);
    results_->sortByColumn(-1, Qt::AscendingOrder);
    results_->setColumnWidth(Name, 170);
    results_->setColumnWidth(Value, 100);
    results_->setColumnWidth(Kind, 120);
    results_->setColumnWidth(Id, 95);
    remember_columns(results_->header(), QStringLiteral("search-results"));

    auto* row = new QHBoxLayout;
    row->setSpacing(4);
    row->addWidget(kind_, 1);
    row->addWidget(find);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addLayout(row);
    layout->addWidget(pages_);
    layout->addWidget(count_);
    layout->addWidget(list_block(results_, this), 1);

    connect(kind_, &QComboBox::currentIndexChanged, pages_, &QStackedWidget::setCurrentIndex);
    connect(find, &QPushButton::clicked, this, &SearchView::search);
    connect(number_, &QLineEdit::returnPressed, this, &SearchView::search);
    connect(results_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (const auto* object = object_at(item)) {
            emit selected(Target::of_object(*object));
        }
    });
    auto* play = new QShortcut(QKeySequence(Qt::Key_Space), results_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(play, &QShortcut::activated, this, [this] {
        if (const auto* object = object_at(results_->currentItem())) {
            emit play_requested(Target::of_object(*object));
        }
    });
    rebuild();
}

QWidget* SearchView::make_loop_page() {
    auto* hint = localized(new QLabel(), Text::SearchLoopHint);
    hint->setObjectName(QStringLiteral("muted"));
    hint->setWordWrap(true);
    auto* layout = new QVBoxLayout;
    layout->addWidget(hint);
    return page_of(layout);
}

QWidget* SearchView::make_bus_page() {
    bus_ = new BusPicker;
    connect(bus_, &BusPicker::popup_opening, this, [this] {
        if (buses_stale_) {
            fill_buses();
        }
    });
    inherited_ = localized(new QCheckBox(), Text::SearchInherited);
    auto* layout = new QVBoxLayout;
    layout->setSpacing(4);
    layout->addWidget(bus_);
    layout->addWidget(inherited_);
    return page_of(layout);
}

QWidget* SearchView::make_storage_page() {
    storage_ = new QComboBox;
    add_localized_item(*storage_, Text::TreeWemStreamed, static_cast<int>(wwiser::MediaStorage::Streamed));
    add_localized_item(*storage_, Text::TreeWemPrefetch, static_cast<int>(wwiser::MediaStorage::Prefetch));
    add_localized_item(*storage_, Text::TreeWemInTheBank, static_cast<int>(wwiser::MediaStorage::Bank));
    auto* layout = new QVBoxLayout;
    layout->addWidget(storage_);
    return page_of(layout);
}

// The settings of the property editor by their names there, in its order
// of groups and then by name; typing finds one by a part of its name.
QWidget* SearchView::make_property_page() {
    property_ = new QComboBox;
    property_->setEditable(true);
    property_->setInsertPolicy(QComboBox::NoInsert);
    property_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    std::set<std::string_view> seen;
    std::vector<std::pair<QString, std::string_view>> entries;
    for (const auto& info : wq::property_table()) {
        if (seen.insert(info.name).second) {
            const QString label = param_label(info.name);  // "Aux send %1" of the repeated fields
            entries.emplace_back(info.repeated ? label.arg(QStringLiteral("1–4")) : label, info.name);
        }
    }
    std::ranges::sort(entries, [](const auto& a, const auto& b) {
        return QString::compare(a.first, b.first, Qt::CaseInsensitive) < 0;
    });
    for (const auto& [label, name] : entries) {
        property_->addItem(label, qs(name));
        property_->setItemData(property_->count() - 1, qs(name), Qt::ToolTipRole);
    }
    property_->completer()->setFilterMode(Qt::MatchContains);
    property_->completer()->setCompletionMode(QCompleter::PopupCompletion);

    compare_ = new QComboBox;
    compare_->addItems(
        {tx(Text::SearchInBank), QStringLiteral("="), QStringLiteral("≠"), QStringLiteral(">"), QStringLiteral("<")});
    number_ = new QLineEdit;
    number_->setValidator(new NumberValidator(number_));
    localized(number_, Text::SearchNumber, &QLineEdit::setPlaceholderText);
    number_->setEnabled(false);
    connect(compare_, &QComboBox::currentIndexChanged, number_, [this](int index) { number_->setEnabled(index != 0); });

    auto* row = new QHBoxLayout;
    row->setSpacing(4);
    row->addWidget(compare_);
    row->addWidget(number_, 1);
    auto* layout = new QVBoxLayout;
    layout->setSpacing(4);
    layout->addWidget(property_);
    layout->addLayout(row);
    return page_of(layout);
}

void SearchView::fill_buses() {
    bus_->set_buses(session_.workspace().hierarchy(), wq::Editor::Bus);
    buses_stale_ = false;
}

void SearchView::focus_search() {
    kind_->setFocus();
}

void SearchView::rebuild() {
    fill_buses();
    if (!last_) {
        return;
    }
    if (!isVisible()) {
        stale_ = true;
        return;
    }
    show_hits(*last_);
}

// A search of a big game takes a good part of a second: after a field edit
// only the found rows are looked at again.
void SearchView::refresh() {
    buses_stale_ = true;
    if (!last_) {
        return;
    }
    if (!isVisible()) {
        values_stale_ = true;
        return;
    }
    update_values();
}

void SearchView::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (stale_ && last_) {
        show_hits(*last_);
    } else if (values_stale_ && last_) {
        update_values();
    }
    stale_ = false;
    values_stale_ = false;
}

// The query of the fields; none if they don't make one (no bus, no number).
std::optional<wq::SearchQuery> SearchView::query() const {
    wq::SearchQuery query;
    query.kind = static_cast<wq::SearchKind>(kind_->currentIndex());
    switch (query.kind) {
        case wq::SearchKind::Loop: break;
        case wq::SearchKind::Bus: {
            const auto selected = bus_->bus();
            if (!selected) {
                return std::nullopt;
            }
            query.bus = *selected;
            query.inherited = inherited_->isChecked();
            break;
        }
        case wq::SearchKind::Storage:
            query.storage = static_cast<wwiser::MediaStorage>(storage_->currentData().toInt());
            break;
        case wq::SearchKind::Property: {
            // the typed text if it names an entry, else the chosen one
            const int typed = property_->findText(property_->currentText(), Qt::MatchFixedString);
            const int index = typed >= 0 ? typed : property_->currentIndex();
            if (index < 0) {
                return std::nullopt;
            }
            query.property = property_->itemData(index).toString().toStdString();
            query.compare = static_cast<wq::Compare>(compare_->currentIndex());
            if (query.compare != wq::Compare::InBank) {
                bool ok = false;
                query.number = QLocale().toDouble(number_->text(), &ok);
                if (!ok) {
                    query.number = number_->text().toDouble(&ok);
                }
                if (!ok) {
                    return std::nullopt;
                }
            }
            break;
        }
    }
    return query;
}

void SearchView::search() {
    const auto made = query();
    if (!made) {
        count_->setText(tx(kind_->currentIndex() == static_cast<int>(wq::SearchKind::Bus) ? Text::SearchNoBuses
                                                                                          : Text::SearchNoNumber));
        return;
    }
    last_ = made;
    show_hits(*made);
}

void SearchView::show_hits(const wq::SearchQuery& query) {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto& workspace = session_.workspace();
    const auto hits = wq::search_objects(workspace.hierarchy(), query);
    const QTreeWidgetItem* current = results_->currentItem();
    const QVariant current_bank = current ? current->data(Name, kBankRole) : QVariant();
    const QVariant current_id = current ? current->data(Name, kIdRole) : QVariant();

    const QSignalBlocker block(results_);  // the rows made again select nothing
    results_->setSortingEnabled(false);
    results_->clear();
    QTreeWidgetItem* again = nullptr;
    for (const auto& hit : std::span(hits).first(std::min(hits.size(), kMaxRows))) {
        const auto bank = workspace.bank_index(hit.object->root());
        const auto id = wwiser::Hierarchy::id(*hit.object);
        if (!bank || !id) {
            continue;
        }
        auto* item = new QTreeWidgetItem(results_);
        item->setText(Name, object_title(*hit.object));
        item->setIcon(Name, object_icon(*hit.object));
        item->setText(Kind, object_kind_text(*hit.object));
        item->setText(Value, value_text(query, hit));
        item->setText(Id, id_text(*id));
        item->setText(Bank, qs(hit.object->root().filename()));
        item->setData(Name, kBankRole, QVariant::fromValue<qulonglong>(*bank));
        item->setData(Name, kIdRole, QVariant::fromValue<qlonglong>(*id));
        if (current && current_bank.toULongLong() == *bank && current_id.toLongLong() == *id) {
            again = item;
        }
    }
    results_->setSortingEnabled(true);
    if (again) {
        results_->setCurrentItem(again);
    }
    count_->setText(hits.size() > kMaxRows ? tx(Text::SearchFoundFirst).arg(hits.size()).arg(kMaxRows)
                                           : tx(Text::SearchFound).arg(hits.size()));
    QApplication::restoreOverrideCursor();
}

// The values of the found objects again. Who is found stays until the next
// search: a row that doesn't match any more is grey, with its value now.
void SearchView::update_values() {
    const auto& workspace = session_.workspace();
    const auto& banks = workspace.banks();
    std::unordered_map<std::size_t, std::unordered_map<std::int64_t, const wwiser::Object*>> objects;  // by bank
    const auto object_of = [&](std::size_t bank, std::int64_t id) -> const wwiser::Object* {
        if (bank >= banks.size()) {
            return nullptr;
        }
        auto [found, added] = objects.try_emplace(bank);
        if (added) {
            for (const wwiser::Object* object : wwiser::hirc_items(*banks[bank].root)) {
                found->second.emplace(wwiser::Hierarchy::id(*object).value_or(0), object);
            }
        }
        const auto object = found->second.find(id);
        return object != found->second.end() ? object->second : nullptr;
    };
    wq::SearchQuery any = *last_;  // the value of a property that doesn't match
    any.compare = wq::Compare::Any;
    for (int i = 0; i < results_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = results_->topLevelItem(i);
        const wwiser::Object* object =
            object_of(item->data(Name, kBankRole).toULongLong(), item->data(Name, kIdRole).toLongLong());
        if (!object) {
            continue;
        }
        const auto hit = wq::search_object(workspace.hierarchy(), *object, *last_);
        const auto shown = hit || last_->kind != wq::SearchKind::Property
                               ? hit
                               : wq::search_object(workspace.hierarchy(), *object, any);
        item->setText(Value, shown ? value_text(*last_, *shown) : QString());
        for (int column = 0; column < results_->columnCount(); ++column) {
            item->setData(column, Qt::ForegroundRole, hit ? QVariant() : QVariant(colors::muted()));
        }
    }
}

QString SearchView::value_text(const wq::SearchQuery& query, const wq::SearchHit& hit) const {
    switch (query.kind) {
        case wq::SearchKind::Loop:
            if (!hit.number) {
                return {};
            }
            return *hit.number == 0 ? tx(Text::SearchLoopForever) : QString::number(*hit.number, 'g', 6);
        case wq::SearchKind::Bus:
            return hit.from ? tx(Text::SearchBusFrom).arg(object_title(*hit.from)) : tx(Text::SearchOwnBus);
        case wq::SearchKind::Storage: {
            QStringList ids;
            for (std::size_t i = 0; i < hit.media.size() && i < kListedMedia; ++i) {
                ids << QStringLiteral("%1.wem").arg(hit.media[i]);
            }
            if (hit.media.size() > kListedMedia) {
                ids << QStringLiteral("…");
            }
            return ids.join(QStringLiteral(", "));
        }
        case wq::SearchKind::Property: {
            const auto* info = wq::property_info(query.property);
            const auto* spec = info ? &info->edit : nullptr;
            if (hit.field) {
                return gui::value_text(hit.field, spec);
            }
            return hit.number ? tx(Text::SearchDefault).arg(number_text(*hit.number, spec)) : QString();
        }
    }
    return {};
}

const wwiser::Object* SearchView::object_at(const QTreeWidgetItem* item) const {
    if (!item) {
        return nullptr;
    }
    const auto& banks = session_.workspace().banks();
    const auto bank = item->data(Name, kBankRole).toULongLong();
    return bank < banks.size() ? wq::hirc_object(*banks[bank].root, item->data(Name, kIdRole).toLongLong()) : nullptr;
}

}  // namespace wq::gui
