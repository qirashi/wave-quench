#include "object_tree_model.h"

#include "gui_text.h"
#include "object_kinds.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "audio/replacement.h"
#include "core/node_text.h"
#include "core/variants.h"

#include <QFileInfo>
#include <QFont>
#include <QMimeData>
#include <QUrl>

#include <algorithm>

namespace wwgui {
namespace {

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

QString storage_text(wwiser::MediaStorage storage) {
    switch (storage) {
        case wwiser::MediaStorage::Bank: return tx(Text::TreeWemInTheBank);
        case wwiser::MediaStorage::Prefetch: return tx(Text::TreeWemPrefetch);
        case wwiser::MediaStorage::Streamed: return tx(Text::TreeWemStreamed);
    }
    return {};
}

}  // namespace

ObjectTreeModel::ObjectTreeModel(Session& session, QObject* parent) : QAbstractItemModel(parent), session_(session) {}

ObjectTreeModel::~ObjectTreeModel() = default;

void ObjectTreeModel::set_roots(std::vector<wwtools::EventNode> roots) {
    beginResetModel();
    roots_.clear();
    for (auto& node : roots) {
        auto root = std::make_unique<Item>();
        root->node = std::move(node);
        root->row = static_cast<int>(roots_.size());
        roots_.push_back(std::move(root));
    }
    endResetModel();
}

void ObjectTreeModel::refresh_rows(const QModelIndex& parent) {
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

void ObjectTreeModel::refresh() {
    refresh_rows({});
}

ObjectTreeModel::Item* ObjectTreeModel::item(const QModelIndex& index) const {
    return static_cast<Item*>(index.internalPointer());
}

const wwtools::EventNode* ObjectTreeModel::node(const QModelIndex& index) const {
    return index.isValid() ? &item(index)->node : nullptr;
}

std::optional<std::int64_t> ObjectTreeModel::media_id(const QModelIndex& index) const {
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

std::vector<std::int64_t> ObjectTreeModel::media_below(const QModelIndex& index) const {
    return index.isValid() ? media_of(*item(index)) : std::vector<std::int64_t>{};
}

std::vector<std::int64_t> ObjectTreeModel::all_media() const {
    std::vector<std::int64_t> ids;
    for (const auto& root : roots_) {
        for (const auto id : media_of(*root)) {
            if (std::ranges::find(ids, id) == ids.end()) {
                ids.push_back(id);
            }
        }
    }
    return ids;
}

bool ObjectTreeModel::repeats_parent(const Item& item, const wwiser::Object* object) const {
    for (const Item* up = &item; up; up = up->parent) {
        if (!up->node.media && up->node.object == object) {
            return true;
        }
    }
    return false;
}

void ObjectTreeModel::populate(Item& item) const {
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

const std::vector<std::int64_t>& ObjectTreeModel::media_of(Item& item) const {
    if (!item.media) {
        std::vector<std::int64_t> ids;
        if (item.node.media) {
            ids.push_back(item.node.media->source_id);
        } else {
            ids = media_ids(session_.workspace().hierarchy(), *item.node.object);
        }
        item.media = std::move(ids);
    }
    return *item.media;
}

bool ObjectTreeModel::changed(Item& item) const {
    const auto& workspace = session_.workspace();
    return std::ranges::any_of(media_of(item), [&](std::int64_t id) { return workspace.media_changed(id); });
}

QModelIndex ObjectTreeModel::index(int row, int column, const QModelIndex& parent) const {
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

QModelIndex ObjectTreeModel::parent(const QModelIndex& child) const {
    if (!child.isValid()) {
        return {};
    }
    Item* up = item(child)->parent;
    return up ? createIndex(up->row, 0, up) : QModelIndex();
}

int ObjectTreeModel::rowCount(const QModelIndex& parent) const {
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

int ObjectTreeModel::columnCount(const QModelIndex&) const {
    return ColumnCount;
}

bool ObjectTreeModel::hasChildren(const QModelIndex& parent) const {
    if (!parent.isValid()) {
        return !roots_.empty();
    }
    return !item(parent)->node.media && rowCount(parent) > 0;
}

QString ObjectTreeModel::name_text(const Item& item) const {
    const auto& node = item.node;
    if (node.media) {
        return QStringLiteral("%1.wem").arg(node.media->source_id);
    }
    return object_title(*node.object);
}

QString ObjectTreeModel::kind_text(const Item& item) const {
    if (item.node.media) {
        return storage_text(item.node.media->storage);
    }
    return object_kind_text(*item.node.object);
}

QVariant ObjectTreeModel::display(Item& item, int column) const {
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
            return places.isEmpty() ? tx(Text::TreeNotLoaded) : places.join(QStringLiteral(", "));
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
            return copy->prefetch ? tx(Text::CommonSizeStart).arg(size) : size;
        }
        case Bank: return qs(node.object->root().filename());
        default: return {};
    }
}

QVariant ObjectTreeModel::foreground(Item& item, int column) const {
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

QString ObjectTreeModel::tooltip(const Item& item) const {
    if (!item.node.media) {
        return {};
    }
    const auto& workspace = session_.workspace();
    QStringList lines;
    for (const auto& location : workspace.locate_media(item.node.media->source_id)) {
        lines << QStringLiteral("%1: %2%3")
                     .arg(qs(workspace.location_name(location)), qs(wwtools::size_text(location.size)),
                          location.prefetch ? tx(Text::TreeStartOnly) : QString());
    }
    return lines.join(QLatin1Char('\n'));
}

QVariant ObjectTreeModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    Item& entry = *item(index);
    switch (role) {
        case Qt::DisplayRole: return display(entry, index.column());
        case Qt::ForegroundRole: return foreground(entry, index.column());
        case Qt::ToolTipRole: return tooltip(entry);
        case Qt::DecorationRole:
            if (index.column() != Name) {
                return {};
            }
            return entry.node.media ? media_icon() : object_icon(*entry.node.object);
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
        default: return {};
    }
}

QVariant ObjectTreeModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    switch (section) {
        case Name: return tx(Text::CommonName);
        case Kind: return tx(Text::CommonType);
        case Id: return tx(Text::CommonID);
        case Media: return tx(Text::CommonWemColumn);
        case Size: return tx(Text::CommonSize);
        case Bank: return tx(Text::CommonBank);
        default: return {};
    }
}

const wwiser::Object* ObjectTreeModel::container(const QModelIndex& index) const {
    const auto* entry = node(index);
    const bool is_container = entry && entry->object && !entry->media && wwtools::takes_sounds(*entry->object);
    return is_container ? entry->object : nullptr;
}

Qt::ItemFlags ObjectTreeModel::flags(const QModelIndex& index) const {
    Qt::ItemFlags result = QAbstractItemModel::flags(index);
    if (media_id(index) || container(index)) {
        result |= Qt::ItemIsDropEnabled;
    }
    return result;
}

QStringList ObjectTreeModel::mimeTypes() const {
    return {QStringLiteral("text/uri-list")};
}

Qt::DropActions ObjectTreeModel::supportedDropActions() const {
    return Qt::CopyAction | Qt::LinkAction | Qt::MoveAction;
}

std::optional<QString> ObjectTreeModel::dropped_wem(const QMimeData* data) {
    if (!data || !data->hasUrls() || data->urls().size() != 1) {
        return std::nullopt;
    }
    const QString file = data->urls().front().toLocalFile();
    if (!wwtools::audio::is_replacement_file(to_path(file)) || !QFileInfo(file).isFile()) {
        return std::nullopt;
    }
    return file;
}

QStringList ObjectTreeModel::dropped_sounds(const QMimeData* data) {
    QStringList files;
    if (!data || !data->hasUrls()) {
        return files;
    }
    for (const QUrl& url : data->urls()) {
        const QString file = url.toLocalFile();
        if (wwtools::audio::is_replacement_file(to_path(file)) && QFileInfo(file).isFile()) {
            files << file;
        }
    }
    return files;
}

bool ObjectTreeModel::canDropMimeData(const QMimeData* data, Qt::DropAction, int, int, const QModelIndex& parent) const {
    if (container(parent)) {
        return !dropped_sounds(data).isEmpty();
    }
    return media_id(parent) && dropped_wem(data);
}

bool ObjectTreeModel::dropMimeData(const QMimeData* data, Qt::DropAction, int, int, const QModelIndex& parent) {
    const auto* entry = node(parent);
    const auto id = media_id(parent);
    if (const auto* target = container(parent)) {
        const auto files = dropped_sounds(data);
        if (files.isEmpty()) {
            return false;
        }
        emit sounds_dropped(target, id.value_or(0), files);
        return true;
    }
    const auto file = dropped_wem(data);
    if (!entry || !id || !file) {
        return false;
    }
    emit sounds_dropped(entry->media ? nullptr : entry->object, *id, {*file});
    return true;
}

}  // namespace wwgui
