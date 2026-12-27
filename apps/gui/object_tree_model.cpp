#include "object_tree_model.h"

#include "bank_reparse.h"

#include "gui_text.h"
#include "object_kinds.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "audio/replacement.h"
#include "core/field_path.h"
#include "core/node_text.h"
#include "core/variants.h"

#include <wwiser/hierarchy.h>

#include <QFileInfo>
#include <QFont>
#include <QMimeData>
#include <QUrl>

#include <algorithm>

namespace wq::gui {
namespace {

const QString kObjectMime = QStringLiteral("application/x-wavequench-object");  // "bank index:object id"

QColor kind_color(const wq::EventNode& node) {
    if (node.media) {
        return colors::muted();
    }
    const std::string_view name = node.object->name();
    if (wwiser::Hierarchy::is_event(*node.object)) {
        return colors::event();
    }
    if (wwiser::Hierarchy::is_action(*node.object)) {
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

std::string bank_language_key(const wq::Workspace& workspace, const wwiser::Root& bank) {
    const auto lang = workspace.bank_language(bank);
    return lang == 0 ? std::string("SFX") : workspace.voice_language_name(lang);
}

}  // namespace

ObjectTreeModel::ObjectTreeModel(Session& session, QObject* parent) : QAbstractItemModel(parent), session_(session) {
    bind_ui_text(this, [this] {
        const int columns = columnCount({});
        if (columns > 0)
            emit headerDataChanged(Qt::Horizontal, 0, columns - 1);
    });
}

ObjectTreeModel::~ObjectTreeModel() = default;

void ObjectTreeModel::set_roots(std::vector<wq::EventNode> roots) {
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

void ObjectTreeModel::rebind(const BankReparse& banks) {
    const auto visit = [&](auto&& self, Item& item) -> void {
        auto& node = item.node;
        const auto* object = banks.object(node.object);
        if (node.media && object && object != node.object) {
            const auto old_sources = wwiser::Hierarchy::sources(*node.object);
            const auto sources = wwiser::Hierarchy::sources(*object);
            const auto old_it = std::ranges::find(old_sources, node.media->source, &wwiser::MediaRef::source);
            const wwiser::MediaRef* matched = nullptr;
            if (old_it != old_sources.end()) {
                const auto index = static_cast<std::size_t>(old_it - old_sources.begin());
                if (index < sources.size() && sources[index].source_id == node.media->source_id) {
                    matched = &sources[index];
                } else {
                    const auto occurrence = std::count_if(
                        old_sources.begin(), old_it,
                        [&](const wwiser::MediaRef& ref) { return ref.source_id == node.media->source_id; });
                    std::ptrdiff_t seen = 0;
                    for (const auto& candidate : sources) {
                        if (candidate.source_id == node.media->source_id && seen++ == occurrence) {
                            matched = &candidate;
                            break;
                        }
                    }
                }
            }
            if (!matched) {
                const auto source = std::ranges::find(sources, node.media->source_id, &wwiser::MediaRef::source_id);
                if (source != sources.end()) {
                    matched = &*source;
                }
            }
            if (matched) {
                node.media = *matched;
            } else {
                node.media->owner = object;
                node.media->source = nullptr;
            }
        }
        node.object = object;
        for (auto& child : item.children) {
            self(self, *child);
        }
    };
    for (auto& root : roots_) {
        visit(visit, *root);
    }
}

void ObjectTreeModel::refresh() {
    refresh_rows({});
}

ObjectTreeModel::Item* ObjectTreeModel::item(const QModelIndex& index) const {
    return static_cast<Item*>(index.internalPointer());
}

const wq::EventNode* ObjectTreeModel::node(const QModelIndex& index) const {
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
    for (auto& child : wq::event_children(session_.workspace().hierarchy(), item.node)) {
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
        const auto& workspace = session_.workspace();
        const auto lang = node.object ? bank_language_key(workspace, node.object->root()) : std::string("SFX");
        return media_title(workspace.names(), node.media->source_id, lang);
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
            const auto size = qs(wq::size_text(copy->size));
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
    if (column == Name && !node.media && !wwiser::Hierarchy::is_action(*node.object) &&
        wq::object_name(*node.object).empty()) {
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
    const auto lang = item.node.object ? bank_language_key(workspace, item.node.object->root()) : std::string("SFX");
    if (const QString source = media_source_path(workspace.names(), item.node.media->source_id, lang);
        !source.isEmpty()) {
        lines << source;
    }
    for (const auto& location : workspace.locate_media(item.node.media->source_id)) {
        lines << QStringLiteral("%1: %2%3")
                     .arg(qs(workspace.location_name(location)), qs(wq::size_text(location.size)),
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
                return mono_font();
            }
            if (index.column() == Name && entry.node.media && changed(entry)) {
                QFont font;
                font.setBold(true);
                return font;
            }
            return {};
        }
        case MediaIdRole: return entry.node.media ? QVariant::fromValue(entry.node.media->source_id) : QVariant();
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
        case Media: return tx(Text::ContentsMediaColumn);
        case Size: return tx(Text::CommonSize);
        case Bank: return tx(Text::CommonBank);
        default: return {};
    }
}

const wwiser::Object* ObjectTreeModel::container(const QModelIndex& index) const {
    const auto* entry = node(index);
    const bool is_container = entry && entry->object && !entry->media && wq::takes_sounds(*entry->object);
    return is_container ? entry->object : nullptr;
}

const wwiser::Object* ObjectTreeModel::draggable(const QModelIndex& index) const {
    const auto* entry = node(index);
    if (!entry || entry->media || !entry->object) {
        return nullptr;
    }
    return session_.workspace().movable_parent(*entry->object) ? entry->object : nullptr;
}

const wwiser::Object* ObjectTreeModel::dragged(const QMimeData* data) const {
    if (!data || !data->hasFormat(kObjectMime)) {
        return nullptr;
    }
    const QStringList parts = QString::fromLatin1(data->data(kObjectMime)).split(QLatin1Char(':'));
    bool bank_ok = false;
    bool id_ok = false;
    const auto bank = parts.size() == 2 ? parts[0].toULongLong(&bank_ok) : 0;
    const auto id = parts.size() == 2 ? parts[1].toLongLong(&id_ok) : 0;
    const auto& banks = session_.workspace().banks();
    if (!bank_ok || !id_ok || bank >= banks.size()) {
        return nullptr;
    }
    return wq::hirc_object(*banks[bank].root, id);
}

// Into another container or actor-mixer of the bank, not inside itself; a
// container keeps a child at least.
bool ObjectTreeModel::takes(const wwiser::Object& to, const wwiser::Object& child) const {
    const auto* from = session_.workspace().movable_parent(child);
    if (!from || from == &to || &to.root() != &child.root() || !wq::may_hold(to, child)) {
        return false;
    }
    if (wq::container_kind(*from) && wq::bank_children(*from).size() < 2) {
        return false;
    }
    const auto inside = wq::subtree(child.root(), wwiser::Hierarchy::id(child).value_or(0));
    return std::ranges::find(inside, wwiser::Hierarchy::id(to).value_or(0)) == inside.end();
}

Qt::ItemFlags ObjectTreeModel::flags(const QModelIndex& index) const {
    Qt::ItemFlags result = QAbstractItemModel::flags(index);
    const auto* entry = node(index);
    if (media_id(index) || container(index) ||
        (entry && !entry->media && entry->object && wq::takes_children(*entry->object))) {
        result |= Qt::ItemIsDropEnabled;
    }
    if (draggable(index)) {
        result |= Qt::ItemIsDragEnabled;
    }
    return result;
}

QStringList ObjectTreeModel::mimeTypes() const {
    return {QStringLiteral("text/uri-list"), kObjectMime};
}

QMimeData* ObjectTreeModel::mimeData(const QModelIndexList& indexes) const {
    const auto* object = indexes.isEmpty() ? nullptr : draggable(indexes.front());
    const auto bank = object ? session_.workspace().bank_index(object->root()) : std::nullopt;
    if (!bank) {
        return nullptr;
    }
    auto* data = new QMimeData;  // owned by the drag
    data->setData(kObjectMime,
                  QStringLiteral("%1:%2").arg(*bank).arg(wwiser::Hierarchy::id(*object).value_or(0)).toLatin1());
    return data;
}

Qt::DropActions ObjectTreeModel::supportedDragActions() const {
    return Qt::MoveAction;
}

Qt::DropActions ObjectTreeModel::supportedDropActions() const {
    return Qt::CopyAction | Qt::LinkAction | Qt::MoveAction;
}

std::optional<QString> ObjectTreeModel::dropped_wem(const QMimeData* data) {
    if (!data || !data->hasUrls() || data->urls().size() != 1) {
        return std::nullopt;
    }
    const QString file = data->urls().front().toLocalFile();
    if (!wq::audio::is_replacement_file(to_path(file)) || !QFileInfo(file).isFile()) {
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
        if (wq::audio::is_replacement_file(to_path(file)) && QFileInfo(file).isFile()) {
            files << file;
        }
    }
    return files;
}

bool ObjectTreeModel::canDropMimeData(const QMimeData* data, Qt::DropAction, int, int,
                                      const QModelIndex& parent) const {
    if (const auto* child = dragged(data)) {
        const auto* entry = node(parent);
        return entry && !entry->media && entry->object && takes(*entry->object, *child);
    }
    if (container(parent)) {
        return !dropped_sounds(data).isEmpty();
    }
    return media_id(parent) && dropped_wem(data);
}

bool ObjectTreeModel::dropMimeData(const QMimeData* data, Qt::DropAction, int, int, const QModelIndex& parent) {
    const auto* entry = node(parent);
    if (const auto* child = dragged(data)) {
        if (!entry || entry->media || !entry->object || !takes(*entry->object, *child)) {
            return false;
        }
        emit child_dropped(child, entry->object);
        return false;  // nothing for the view to remove: the edit rebuilds it
    }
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

}  // namespace wq::gui
