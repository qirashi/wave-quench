#include "events_view.hpp"

#include "blocks.hpp"
#include "events_model.hpp"
#include "icons.hpp"
#include "inspector.hpp"
#include "player_bar.hpp"
#include "qt_text.hpp"
#include "session.hpp"

#include "core/node_text.hpp"
#include "core/wem_info.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QShortcut>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QTreeView>
#include <QVBoxLayout>

#include <exception>

namespace wwgui {

// Filters events (top rows); everything below a shown event is shown.
class EventsFilter final : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

    void set(const QString& text, bool only_media, bool only_changed, const QString& bank) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        beginFilterChange();
#endif
        text_ = text.trimmed();
        only_media_ = only_media;
        only_changed_ = only_changed;
        bank_ = bank;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
        invalidateRowsFilter();
#endif
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override {
        if (parent.isValid()) {
            return true;
        }
        const QModelIndex index = sourceModel()->index(row, 0, parent);
        if (!bank_.isEmpty() && index.data(EventsModel::BankRole).toString() != bank_) {
            return false;
        }
        if (only_media_ && !index.data(EventsModel::HasMediaRole).toBool()) {
            return false;
        }
        if (only_changed_ && !index.data(EventsModel::ChangedRole).toBool()) {
            return false;
        }
        return text_.isEmpty() || index.data(EventsModel::SearchRole).toString().contains(text_, Qt::CaseInsensitive);
    }

private:
    QString text_;
    QString bank_;
    bool only_media_ = false;
    bool only_changed_ = false;
};

namespace {

const QString kWemFolder = QStringLiteral("wem");

std::optional<std::int64_t> object_id(const wwiser::Object& object) {
    const auto* field = wwtools::id_field(object);
    return field ? wwiser::as_int(field->value()) : std::nullopt;
}

QString object_title(const wwiser::Object& object) {
    const auto name = wwtools::object_name(object);
    if (!name.empty()) {
        return qs(name);
    }
    const auto id = object_id(object);
    return id ? QStringLiteral("#%1").arg(*id) : qs(wwtools::object_kind(object));
}

QPushButton* button(const QString& text, const QString& icon, bool main = false) {
    auto* result = new QPushButton(icons::get(icon), text);
    result->setDefault(main);  // outlined with the accent
    return result;
}

}  // namespace

EventsView::EventsView(Session& session, Playback& playback, QWidget* parent)
    : QWidget(parent), session_(session), playback_(playback) {
    model_ = new EventsModel(session_, this);
    filter_ = new EventsFilter(this);
    filter_->setSourceModel(model_);

    tree_ = new QTreeView(this);
    tree_->setModel(filter_);
    tree_->setUniformRowHeights(true);
    tree_->setAlternatingRowColors(false);
    tree_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree_->setAcceptDrops(true);
    tree_->setDragDropMode(QAbstractItemView::DropOnly);
    tree_->setDragDropOverwriteMode(true);
    tree_->setDropIndicatorShown(true);
    tree_->header()->setSortIndicator(-1, Qt::AscendingOrder);
    tree_->setSortingEnabled(true);
    tree_->header()->setStretchLastSection(true);
    tree_->setColumnWidth(EventsModel::Name, 260);
    tree_->setColumnWidth(EventsModel::Kind, 110);
    tree_->setColumnWidth(EventsModel::Id, 95);
    tree_->setColumnWidth(EventsModel::Media, 150);
    tree_->setColumnWidth(EventsModel::Size, 90);

    inspector_ = new Inspector(this);

    auto* center = new QWidget(this);
    auto* center_layout = new QVBoxLayout(center);
    center_layout->setContentsMargins(0, 0, 0, 0);
    center_layout->setSpacing(6);
    center_layout->addWidget(make_filters());
    center_layout->addWidget(list_block(tree_, center));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(with_inspector(center, inspector_, this));

    connect(tree_->selectionModel(), &QItemSelectionModel::currentChanged, this, &EventsView::show_details);
    connect(model_, &EventsModel::media_dropped, this, &EventsView::replace_with);
    connect(filter_, &QAbstractItemModel::rowsInserted, this, &EventsView::update_count);
    connect(filter_, &QAbstractItemModel::rowsRemoved, this, &EventsView::update_count);
    connect(filter_, &QAbstractItemModel::modelReset, this, &EventsView::update_count);
    connect(filter_, &QAbstractItemModel::layoutChanged, this, &EventsView::update_count);
    auto* play = new QShortcut(QKeySequence(Qt::Key_Space), tree_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(play, &QShortcut::activated, this, &EventsView::toggle_playback);
    show_details();
}

QWidget* EventsView::make_filters() {
    auto* bar = new QWidget(this);
    search_ = new QLineEdit(bar);
    search_->addAction(icons::get(QStringLiteral("search")), QLineEdit::LeadingPosition);
    search_->setPlaceholderText(tr("Фильтр по имени или ID события, звука, .wem"));
    search_->setClearButtonEnabled(true);
    only_media_ = new QCheckBox(tr("Только с .wem"), bar);
    only_changed_ = new QCheckBox(tr("Изменённые"), bar);
    bank_ = new QComboBox(bar);
    bank_->setMinimumWidth(180);
    count_ = new QLabel(bar);
    count_->setObjectName(QStringLiteral("muted"));

    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(search_, 1);
    layout->addWidget(only_media_);
    layout->addWidget(only_changed_);
    layout->addWidget(bank_);
    layout->addWidget(count_);

    const auto apply = [this] { apply_filter(); };
    connect(search_, &QLineEdit::textChanged, this, apply);
    connect(only_media_, &QCheckBox::toggled, this, apply);
    connect(only_changed_, &QCheckBox::toggled, this, apply);
    connect(bank_, &QComboBox::currentIndexChanged, this, apply);
    return bar;
}

void EventsView::fill_banks() {
    const QString current = bank_->currentText();
    QSignalBlocker block(bank_);
    bank_->clear();
    bank_->addItem(tr("Все банки"));
    QStringList banks;
    for (const auto* event : session_.workspace().hierarchy().events()) {
        const QString bank = qs(event->root().filename());
        if (banks.isEmpty() || banks.back() != bank) {
            banks << bank;
        }
    }
    banks.removeDuplicates();
    bank_->addItems(banks);
    bank_->setCurrentIndex(std::max(0, bank_->findText(current)));
}

void EventsView::apply_filter() {
    filter_->set(search_->text(), only_media_->isChecked(), only_changed_->isChecked(),
                 bank_->currentIndex() > 0 ? bank_->currentText() : QString());
    update_count();
}

void EventsView::rebuild() {
    fill_banks();
    model_->rebuild();
    apply_filter();
    show_details();
}

void EventsView::refresh() {
    model_->refresh();
    if (only_changed_->isChecked()) {
        apply_filter();  // the marks the filter looks at have changed
    }
    show_details();
}

void EventsView::set_search(const QString& text) {
    search_->setText(text);
}

void EventsView::update_count() {
    count_->setText(tr("%1 из %2").arg(filter_->rowCount()).arg(model_->rowCount()));
}

QModelIndex EventsView::current_source() const {
    return filter_->mapToSource(tree_->currentIndex());
}

void EventsView::show_details() {
    inspector_->clear();
    const QModelIndex index = current_source();
    const auto* node = model_->node(index);
    if (!node) {
        inspector_->set_title(tr("Ничего не выбрано"));
        inspector_->add_text(session_.workspace().empty()
                                 ? tr("Откройте банки (.bnk), пакеты (.pck) или папку игры: кнопка «Открыть» или "
                                      "перетаскивание в окно.")
                                 : tr("Выберите событие, звук или .wem. Чтобы заменить .wem, перетащите файл на "
                                      "строку звука."));
        inspector_->finish();
        return;
    }
    if (const auto id = current_media()) {
        show_media(*id, node->media ? node->media->owner : node->object);
    } else {
        show_object(index);
    }
    inspector_->finish();
}

std::optional<std::int64_t> EventsView::current_media() const {
    const QModelIndex index = current_source();
    const auto* node = model_->node(index);
    if (!node) {
        return std::nullopt;
    }
    if (node->media) {
        return node->media->source_id;
    }
    const auto id = model_->media_id(index);
    return id && node->object->name() == "CAkSound" ? id : std::nullopt;
}

void EventsView::toggle_playback() {
    if (const auto id = current_media(); id && session_.workspace().preferred_copy(*id)) {
        playback_.toggle(playback_.media(*id));
    }
}

void EventsView::show_media(std::int64_t id, const wwiser::Object* owner) {
    const auto& workspace = session_.workspace();
    inspector_->set_title(QStringLiteral("%1.wem").arg(id),
                          owner ? tr("%1 %2").arg(qs(wwtools::object_kind(*owner)), object_title(*owner)) : QString());

    const auto copies = workspace.locate_media(id);
    const auto change = std::ranges::find_if(workspace.changes(), [id](const wwtools::Change& item) {
        return item.kind == wwtools::ChangeKind::Media && item.location.id == id;
    });
    const bool changed = change != workspace.changes().end();

    if (const auto copy = workspace.preferred_copy(id)) {
        try {
            const auto bytes = changed ? change->replacement : workspace.media_bytes(*copy);
            const auto info = wwtools::read_wem_info(bytes);
            inspector_->add_widget(new PlayerBar(playback_, playback_.media(id), playback_.original_media(id),
                                                 info ? info->seconds() : std::nullopt));
            if (!changed && copy->prefetch) {
                inspector_->add_text(tr("В банке только начало звука: откройте его .pck, чтобы слушать целиком"),
                                     QStringLiteral("hint"));
            }
            inspector_->add_section(changed ? tr("Замена") : tr("Файл"));
            if (changed) {
                inspector_->add_row(tr("Файл"), qs(change->source.filename()));
            }
            inspector_->add_wem_rows(bytes, !changed && copy->prefetch);
            if (changed) {
                inspector_->add_section(tr("Оригинал"));
                inspector_->add_wem_rows(change->original, change->location.prefetch);
            }
        } catch (const std::exception& e) {
            inspector_->add_text(qs(e.what()), QStringLiteral("warning"));
        }
    }

    inspector_->add_section(tr("Где лежит"));
    if (copies.empty()) {
        inspector_->add_text(tr("Не найден в открытых файлах. Потоковые .wem лежат в .pck или отдельными файлами "
                                "рядом с банками — откройте их тоже."),
                             QStringLiteral("warning"));
    }
    for (const auto& copy : copies) {
        inspector_->add_row(qs(workspace.location_name(copy)),
                            copy.prefetch ? tr("%1, только начало").arg(qs(wwtools::size_text(copy.size)))
                                          : qs(wwtools::size_text(copy.size)));
    }

    auto* replace_button = button(tr("Заменить .wem…"), QStringLiteral("replace"), true);
    auto* extract_button = button(tr("Извлечь…"), QStringLiteral("extract"));
    auto* revert_button = button(tr("Вернуть оригинал"), QStringLiteral("undo"));
    replace_button->setEnabled(!copies.empty());
    extract_button->setEnabled(!copies.empty());
    revert_button->setEnabled(changed);
    connect(replace_button, &QPushButton::clicked, this, [this, id] { replace(id); });
    connect(extract_button, &QPushButton::clicked, this, [this, id] { extract(id); });
    connect(revert_button, &QPushButton::clicked, this, [this, id] { session_.revert_media(id); });

    auto* buttons = new QWidget;
    auto* row = new QHBoxLayout(buttons);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(extract_button);
    row->addWidget(revert_button);
    inspector_->add_widget(replace_button);
    inspector_->add_widget(buttons);
    inspector_->add_text(tr("Можно просто перетащить .wem на строку звука"), QStringLiteral("hint"));
}

void EventsView::show_object(const QModelIndex& index) {
    const auto& workspace = session_.workspace();
    const auto& object = *model_->node(index)->object;
    const auto id = object_id(object);
    inspector_->set_title(object.name().starts_with("CAkAction") ? qs(wwtools::action_type(object))
                                                                : object_title(object),
                          qs(wwtools::object_kind(object)));

    inspector_->add_section(tr("Объект"));
    if (id) {
        inspector_->add_row(tr("ID"), id_text(*id), true);
    }
    inspector_->add_row(tr("Банк"), qs(object.root().filename()));
    if (const auto* parent = workspace.hierarchy().parent(object)) {
        inspector_->add_row(tr("Родитель"),
                            tr("%1 %2").arg(qs(wwtools::object_kind(*parent)), object_title(*parent)));
    }
    const auto children = workspace.hierarchy().children(object);
    if (!children.empty()) {
        inspector_->add_row(tr("Детей"), QString::number(children.size()));
    }

    const auto media = model_->media_below(index);
    const auto changed = std::ranges::count_if(media, [&](std::int64_t item) { return workspace.media_changed(item); });
    inspector_->add_section(tr(".wem"));
    inspector_->add_row(tr("Всего"), QString::number(media.size()));
    inspector_->add_row(tr("Заменено"), QString::number(changed));

    auto* tree_button = button(tr("Показать в структуре банка"), QStringLiteral("tree"));
    auto* extract_button = button(tr("Извлечь все .wem…"), QStringLiteral("extract"));
    extract_button->setEnabled(!media.empty());
    const wwiser::Object* target = &object;
    connect(tree_button, &QPushButton::clicked, this, [this, target] { emit show_in_tree(target); });
    const QString name = object_title(object);
    connect(extract_button, &QPushButton::clicked, this, [this, media, name] { extract_all(media, name); });
    inspector_->add_widget(tree_button);
    inspector_->add_widget(extract_button);
}

void EventsView::replace(std::int64_t id) {
    const QString file = QFileDialog::getOpenFileName(this, tr("Заменить %1.wem").arg(id), last_folder(kWemFolder),
                                                      tr("Звук Wwise (*.wem);;Все файлы (*)"));
    if (!file.isEmpty()) {
        remember_folder(kWemFolder, file);
        replace_with(id, file);
    }
}

void EventsView::replace_with(std::int64_t id, const QString& file) {
    if (const auto error = session_.replace_media(id, file)) {
        QMessageBox::warning(this, tr("Замена .wem"), *error);
    }
}

void EventsView::extract(std::int64_t id) {
    const auto& workspace = session_.workspace();
    const auto copy = workspace.preferred_copy(id);
    if (!copy) {
        return;
    }
    const QString start = last_folder(kWemFolder) + QStringLiteral("/%1.wem").arg(id);
    const QString file = QFileDialog::getSaveFileName(this, tr("Извлечь .wem"), start, tr("Звук Wwise (*.wem)"));
    if (file.isEmpty()) {
        return;
    }
    remember_folder(kWemFolder, file);
    try {
        if (!write_file(file, workspace.media_bytes(*copy))) {
            QMessageBox::warning(this, tr("Извлечь .wem"), tr("Не удалось записать %1").arg(file));
            return;
        }
        session_.log(copy->prefetch ? wwiser::LogLevel::Warning : wwiser::LogLevel::Info,
                     copy->prefetch ? tr("%1: в банке только начало звука, остальное в потоковом файле").arg(file)
                                    : tr("Извлечено: %1").arg(file));
    } catch (const std::exception& e) {
        QMessageBox::warning(this, tr("Извлечь .wem"), qs(e.what()));
    }
}

void EventsView::extract_all(const std::vector<std::int64_t>& ids, const QString& name) {
    const QString folder =
        QFileDialog::getExistingDirectory(this, tr("Извлечь .wem: %1").arg(name), last_folder(kWemFolder));
    if (folder.isEmpty()) {
        return;
    }
    remember_folder(kWemFolder, folder);
    const auto& workspace = session_.workspace();
    int written = 0;
    int partial = 0;
    for (const auto id : ids) {
        const auto copy = workspace.preferred_copy(id);
        if (!copy) {
            continue;
        }
        try {
            if (write_file(folder + QStringLiteral("/%1.wem").arg(id), workspace.media_bytes(*copy))) {
                ++written;
                partial += copy->prefetch ? 1 : 0;
            }
        } catch (const std::exception& e) {
            session_.log(wwiser::LogLevel::Error, qs(e.what()));
        }
    }
    session_.log(partial ? wwiser::LogLevel::Warning : wwiser::LogLevel::Info,
                 tr("Извлечено %1 .wem в %2%3")
                     .arg(written)
                     .arg(folder, partial ? tr(" (у %1 только начало: откройте их .pck)").arg(partial) : QString()));
}

}  // namespace wwgui
