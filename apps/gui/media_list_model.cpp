#include "media_list_model.h"

#include "gui_text.h"
#include "object_kinds.h"
#include "object_tree_model.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "core/node_text.h"

namespace wq::gui {

MediaListModel::MediaListModel(Session& session, QObject* parent) : QAbstractTableModel(parent), session_(session) {
    bind_ui_text(this, [this] {
        const int columns = columnCount({});
        if (columns > 0)
            emit headerDataChanged(Qt::Horizontal, 0, columns - 1);
    });
}

void MediaListModel::set_media(std::vector<wq::MediaLocation> media) {
    beginResetModel();
    media_ = std::move(media);
    endResetModel();
}

void MediaListModel::refresh() {
    if (!media_.empty()) {
        emit dataChanged(index(0, 0), index(rowCount() - 1, ColumnCount - 1));
    }
}

const wq::MediaLocation* MediaListModel::location(const QModelIndex& index) const {
    return index.isValid() && index.row() < rowCount() ? &media_[static_cast<std::size_t>(index.row())] : nullptr;
}

std::vector<std::int64_t> MediaListModel::ids() const {
    std::vector<std::int64_t> ids;
    ids.reserve(media_.size());
    for (const auto& location : media_) {
        ids.push_back(location.id);
    }
    return ids;
}

int MediaListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(media_.size());
}

int MediaListModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QString MediaListModel::used_by(std::int64_t id) const {
    const auto owners = session_.workspace().media_owners(id);
    if (owners.empty()) {
        return {};
    }
    QString text = object_title(*owners.front());
    if (owners.size() > 1) {
        text += tx(Text::CommonAndMore).arg(owners.size() - 1);
    }
    return text;
}

QVariant MediaListModel::data(const QModelIndex& index, int role) const {
    const auto* item = location(index);
    if (!item) {
        return {};
    }
    const auto& workspace = session_.workspace();
    const auto lang_id = workspace.copy_language(*item);
    const std::string lang = lang_id == 0 ? std::string("SFX") : workspace.voice_language_name(lang_id);
    const bool changed = workspace.media_changed(item->id);
    switch (role) {
        case Qt::DisplayRole:
            switch (index.column()) {
                case Id: return media_title(workspace.names(), item->id, lang);
                case Size: {
                    const auto size = qs(wq::size_text(item->size));
                    return item->prefetch ? tx(Text::CommonSizeStart).arg(size) : size;
                }
                case Location: return qs(workspace.location_name(*item));
                case UsedBy: return used_by(item->id);
                case Status: return changed ? tx(Text::CommonReplaced) : QString();
                default: return {};
            }
        case Qt::ToolTipRole: {
            const QString source = media_source_path(workspace.names(), item->id, lang);
            return source.isEmpty() ? QVariant() : QVariant(source);
        }
        case Qt::DecorationRole: return index.column() == Id ? media_icon() : QVariant();
        case Qt::ForegroundRole:
            if (index.column() == Status || (index.column() == Id && changed)) {
                return colors::modified();
            }
            return index.column() == Size || index.column() == Location ? QVariant(colors::muted()) : QVariant();
        case Qt::FontRole:
            if (index.column() == Size ||
                (index.column() == Id && media_source_path(workspace.names(), item->id, lang).isEmpty())) {
                return QVariant(mono_font());
            }
            return QVariant();
        case Qt::TextAlignmentRole:
            return index.column() == Size ? QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter) : QVariant();
        default: return {};
    }
}

QVariant MediaListModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    switch (section) {
        case Id: return tx(Text::CommonWemColumn);
        case Size: return tx(Text::CommonSize);
        case Location: return tx(Text::MediaListWhere);
        case UsedBy: return tx(Text::CommonUsedIn);
        case Status: return tx(Text::CommonStatus);
        default: return {};
    }
}

Qt::ItemFlags MediaListModel::flags(const QModelIndex& index) const {
    return QAbstractTableModel::flags(index) | (index.isValid() ? Qt::ItemIsDropEnabled : Qt::NoItemFlags);
}

QStringList MediaListModel::mimeTypes() const {
    return {QStringLiteral("text/uri-list")};
}

Qt::DropActions MediaListModel::supportedDropActions() const {
    return Qt::CopyAction | Qt::LinkAction | Qt::MoveAction;
}

bool MediaListModel::canDropMimeData(const QMimeData* data, Qt::DropAction, int, int, const QModelIndex& parent) const {
    return location(parent) && ObjectTreeModel::dropped_wem(data);
}

bool MediaListModel::dropMimeData(const QMimeData* data, Qt::DropAction, int, int, const QModelIndex& parent) {
    const auto* item = location(parent);
    const auto file = ObjectTreeModel::dropped_wem(data);
    if (!item || !file) {
        return false;
    }
    emit media_dropped(item->id, *file);
    return true;
}

}  // namespace wq::gui
