#include "events_model.hpp"

#include "qt_text.hpp"
#include "session.hpp"
#include "style.hpp"

#include "core/node_text.hpp"

#include <QFileInfo>
#include <QFont>
#include <QMimeData>
#include <QUrl>

#include <algorithm>

namespace wwgui {
namespace {

bool is_event(const wwiser::Object& object) {
    return object.name() == "CAkEvent" || object.name() == "CAkDialogueEvent";
}

QColor kind_color(const wwtools::EventNode& node) {
    if (node.media) {
        return colors::muted();
    }
    const std::string_view name = node.object->name();
    if (is_event(*node.object)) {
        return colors::event();
    }
    if (name.starts_with("CAkAction")) {
        return colors::action();
    }
    if (name == "CAkSound" || name == "CAkMusicTrack") {
        return colors::sound();
    }
    return colors::container();
}

std::optional<std::int64_t> object_id(const wwiser::Object& object) {
    const auto* field = wwtools::id_field(object);
    return field ? wwiser::as_int(field->value()) : std::nullopt;
}

QString storage_text(wwiser::MediaStorage storage) {
    switch (storage) {
        case wwiser::MediaStorage::Bank: return EventsModel::tr(".wem в банке");
        case wwiser::MediaStorage::Prefetch: return EventsModel::tr(".wem prefetch");
        case wwiser::MediaStorage::Streamed: return EventsModel::tr(".wem поток");
    }
    return {};
}

}  // namespace

EventsModel::EventsModel(Session& session, QObject* parent) : QAbstractItemModel(parent), session_(session) {}

EventsModel::~EventsModel() = default;

void EventsModel::rebuild() {
    beginResetModel();
    roots_.clear();
    for (const auto* event : session_.workspace().hierarchy().events()) {
        auto root = std::make_unique<Item>();
        root->node = {event, std::nullopt};
        root->row = static_cast<int>(roots_.size());
        roots_.push_back(std::move(root));
    }
    endResetModel();
}

void EventsModel::refresh_rows(const QModelIndex& parent) {
    const int rows = rowCount(parent);
    if (rows == 0) {
        return;
    }
    emit dataChanged(index(0, 0, parent), index(rows - 1, ColumnCount - 1, parent));
    for (int row = 0; row < rows; ++row) {
        const QModelIndex child = index(row, 0, parent);
        if (item(child)->populated) {
            refresh_rows(child);
        }
    }
}

void EventsModel::refresh() {
    refresh_rows({});
}

EventsModel::Item* EventsModel::item(const QModelIndex& index) const {
    return static_cast<Item*>(index.internalPointer());
}

const wwtools::EventNode* EventsModel::node(const QModelIndex& index) const {
    return index.isValid() ? &item(index)->node : nullptr;
}

std::optional<std::int64_t> EventsModel::media_id(const QModelIndex& index) const {
    if (!index.isValid()) {
        return std::nullopt;
    }
    const auto& node = item(index)->node;
    if (node.media) {
        return node.media->source_id;
    }
    const auto sources = wwiser::Hierarchy::sources(*node.object);
    if (sources.size() == 1) {
        return sources.front().source_id;
    }
    return std::nullopt;
}

std::vector<std::int64_t> EventsModel::media_below(const QModelIndex& index) const {
    return index.isValid() ? media_of(*item(index)) : std::vector<std::int64_t>{};
}

bool EventsModel::repeats_parent(const Item& item, const wwiser::Object* object) const {
    for (const Item* up = &item; up; up = up->parent) {
        if (!up->node.media && up->node.object == object) {
            return true;
        }
    }
    return false;
}

void EventsModel::populate(Item& item) const {
    if (item.populated) {
        return;
    }
    item.populated = true;
    for (auto& child : wwtools::event_children(session_.workspace().hierarchy(), item.node)) {
        if (!child.media && repeats_parent(item, child.object)) {
            continue;
        }
        auto entry = std::make_unique<Item>();
        entry->node = std::move(child);
        entry->parent = &item;
        entry->row = static_cast<int>(item.children.size());
        item.children.push_back(std::move(entry));
    }
}

const std::vector<std::int64_t>& EventsModel::media_of(Item& item) const {
    if (!item.media) {
        std::vector<std::int64_t> ids;
        if (item.node.media) {
            ids.push_back(item.node.media->source_id);
        } else {
            for (const auto& ref : session_.workspace().hierarchy().media(*item.node.object)) {
                if (std::ranges::find(ids, ref.source_id) == ids.end()) {
                    ids.push_back(ref.source_id);
                }
            }
        }
        item.media = std::move(ids);
    }
    return *item.media;
}

bool EventsModel::changed(Item& item) const {
    const auto& workspace = session_.workspace();
    return std::ranges::any_of(media_of(item), [&](std::int64_t id) { return workspace.media_changed(id); });
}

QModelIndex EventsModel::index(int row, int column, const QModelIndex& parent) const {
    if (row < 0 || column < 0 || column >= ColumnCount) {
        return {};
    }
    if (!parent.isValid()) {
        return row < static_cast<int>(roots_.size()) ? createIndex(row, column, roots_[row].get()) : QModelIndex();
    }
    Item* up = item(parent);
    populate(*up);
    return row < static_cast<int>(up->children.size()) ? createIndex(row, column, up->children[row].get())
                                                        : QModelIndex();
}

QModelIndex EventsModel::parent(const QModelIndex& child) const {
    if (!child.isValid()) {
        return {};
    }
    Item* up = item(child)->parent;
    return up ? createIndex(up->row, 0, up) : QModelIndex();
}

int EventsModel::rowCount(const QModelIndex& parent) const {
    if (!parent.isValid()) {
        return static_cast<int>(roots_.size());
    }
    if (parent.column() != 0) {
        return 0;
    }
    Item* up = item(parent);
    populate(*up);
    return static_cast<int>(up->children.size());
}

int EventsModel::columnCount(const QModelIndex&) const {
    return ColumnCount;
}

bool EventsModel::hasChildren(const QModelIndex& parent) const {
    if (!parent.isValid()) {
        return !roots_.empty();
    }
    return !item(parent)->node.media && rowCount(parent) > 0;
}

QString EventsModel::name_text(const Item& item) const {
    const auto& node = item.node;
    if (node.media) {
        return QStringLiteral("%1.wem").arg(node.media->source_id);
    }
    if (node.object->name().starts_with("CAkAction")) {
        return qs(wwtools::action_type(*node.object));
    }
    const auto name = wwtools::object_name(*node.object);
    if (!name.empty()) {
        return qs(name);
    }
    const auto id = object_id(*node.object);
    return id ? QStringLiteral("#%1").arg(*id) : QStringLiteral("—");
}

QString EventsModel::kind_text(const Item& item) const {
    if (item.node.media) {
        return storage_text(item.node.media->storage);
    }
    return qs(wwtools::object_kind(*item.node.object));
}

QVariant EventsModel::display(Item& item, int column) const {
    const auto& workspace = session_.workspace();
    const auto& node = item.node;
    switch (column) {
        case Name: return name_text(item);
        case Kind: return kind_text(item);
        case Id: {
            if (node.media) {
                return id_text(node.media->source_id);
            }
            const auto id = object_id(*node.object);
            return id ? id_text(*id) : QString();
        }
        case Media: {
            if (!node.media) {
                const auto count = media_of(item).size();
                return count == 0 ? QString() : QString::number(count);
            }
            QStringList places;
            for (const auto& location : workspace.locate_media(node.media->source_id)) {
                places << qs(workspace.location_name(location));
            }
            return places.isEmpty() ? tr("не загружен") : places.join(QStringLiteral(", "));
        }
        case Size: {
            if (!node.media) {
                return {};
            }
            const auto copy = workspace.preferred_copy(node.media->source_id);
            if (!copy) {
                return {};
            }
            const auto size = qs(wwtools::size_text(copy->size));
            return copy->prefetch ? tr("%1 (начало)").arg(size) : size;
        }
        case Bank: return qs(node.object->root().filename());
        default: return {};
    }
}

QVariant EventsModel::foreground(Item& item, int column) const {
    const auto& node = item.node;
    if (column == Kind) {
        return kind_color(node);
    }
    if (column == Name && node.media && changed(item)) {
        return colors::modified();
    }
    if (column == Name && !node.media && !node.object->name().starts_with("CAkAction") &&
        wwtools::object_name(*node.object).empty()) {
        return colors::muted();
    }
    if (column == Media && node.media && session_.workspace().locate_media(node.media->source_id).empty()) {
        return colors::error();
    }
    if (column == Bank || column == Id || column == Size) {
        return colors::muted();
    }
    return {};
}

QString EventsModel::tooltip(const Item& item) const {
    if (!item.node.media) {
        return {};
    }
    const auto& workspace = session_.workspace();
    QStringList lines;
    for (const auto& location : workspace.locate_media(item.node.media->source_id)) {
        lines << tr("%1: %2%3")
                     .arg(qs(workspace.location_name(location)), qs(wwtools::size_text(location.size)),
                          location.prefetch ? tr(", только начало") : QString());
    }
    return lines.join(QLatin1Char('\n'));
}

QVariant EventsModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    Item& entry = *item(index);
    switch (role) {
        case Qt::DisplayRole: return display(entry, index.column());
        case Qt::ForegroundRole: return foreground(entry, index.column());
        case Qt::ToolTipRole: return tooltip(entry);
        case Qt::FontRole: {
            if (index.column() == Id || index.column() == Size) {
                return monoFont();
            }
            if (index.column() == Name && entry.node.media && changed(entry)) {
                QFont font;
                font.setBold(true);
                return font;
            }
            return {};
        }
        case MediaIdRole:
            return entry.node.media ? QVariant::fromValue(entry.node.media->source_id) : QVariant();
        case ChangedRole: return changed(entry);
        case HasMediaRole: return !media_of(entry).empty();
        case BankRole: return qs(entry.node.object->root().filename());
        case SearchRole: {
            QString text = name_text(entry) + QLatin1Char(' ') + display(entry, Id).toString();
            for (const auto id : media_of(entry)) {
                text += QLatin1Char(' ') + id_text(id);
            }
            return text;
        }
        default: return {};
    }
}

QVariant EventsModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    switch (section) {
        case Name: return tr("Имя");
        case Kind: return tr("Тип");
        case Id: return tr("ID");
        case Media: return tr(".wem");
        case Size: return tr("Размер");
        case Bank: return tr("Банк");
        default: return {};
    }
}

Qt::ItemFlags EventsModel::flags(const QModelIndex& index) const {
    Qt::ItemFlags result = QAbstractItemModel::flags(index);
    if (media_id(index)) {
        result |= Qt::ItemIsDropEnabled;
    }
    return result;
}

QStringList EventsModel::mimeTypes() const {
    return {QStringLiteral("text/uri-list")};
}

Qt::DropActions EventsModel::supportedDropActions() const {
    return Qt::CopyAction | Qt::LinkAction | Qt::MoveAction;
}

std::optional<QString> EventsModel::dropped_wem(const QMimeData* data) {
    if (!data || !data->hasUrls() || data->urls().size() != 1) {
        return std::nullopt;
    }
    const QString file = data->urls().front().toLocalFile();
    if (!file.endsWith(QStringLiteral(".wem"), Qt::CaseInsensitive) || !QFileInfo(file).isFile()) {
        return std::nullopt;
    }
    return file;
}

bool EventsModel::canDropMimeData(const QMimeData* data, Qt::DropAction, int, int, const QModelIndex& parent) const {
    return media_id(parent) && dropped_wem(data);
}

bool EventsModel::dropMimeData(const QMimeData* data, Qt::DropAction, int, int, const QModelIndex& parent) {
    const auto id = media_id(parent);
    const auto file = dropped_wem(data);
    if (!id || !file) {
        return false;
    }
    emit media_dropped(*id, *file);
    return true;
}

}  // namespace wwgui
