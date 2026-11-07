#include "media_list_model.hpp"

#include "object_kinds.hpp"
#include "object_tree_model.hpp"
#include "qt_text.hpp"
#include "session.hpp"
#include "style.hpp"

#include "core/node_text.hpp"

namespace wwgui {

MediaListModel::MediaListModel(Session& session, QObject* parent) : QAbstractTableModel(parent), session_(session) {}

void MediaListModel::set_media(std::vector<wwtools::MediaLocation> media) {
    beginResetModel();
    media_ = std::move(media);
    endResetModel();
}

void MediaListModel::refresh() {
    if (!media_.empty()) {
        emit dataChanged(index(0, 0), index(rowCount() - 1, ColumnCount - 1));
    }
}

const wwtools::MediaLocation* MediaListModel::location(const QModelIndex& index) const {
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
        text += tr(" и ещё %1").arg(owners.size() - 1);
    }
    return text;
}

QVariant MediaListModel::data(const QModelIndex& index, int role) const {
    const auto* item = location(index);
    if (!item) {
        return {};
    }
    const bool changed = session_.workspace().media_changed(item->id);
    switch (role) {
        case Qt::DisplayRole:
            switch (index.column()) {
                case Id: return QStringLiteral("%1.wem").arg(item->id);
                case Size: {
                    const auto size = qs(wwtools::size_text(item->size));
                    return item->prefetch ? tr("%1 (начало)").arg(size) : size;
                }
                case Location: return qs(session_.workspace().location_name(*item));
                case UsedBy: return used_by(item->id);
                case Status: return changed ? tr("заменён") : QString();
                default: return {};
            }
        case Qt::DecorationRole: return index.column() == Id ? media_icon() : QVariant();
        case Qt::ForegroundRole:
            if (index.column() == Status || (index.column() == Id && changed)) {
                return colors::modified();
            }
            return index.column() == Size || index.column() == Location ? QVariant(colors::muted()) : QVariant();
        case Qt::FontRole: return index.column() == Id || index.column() == Size ? QVariant(monoFont()) : QVariant();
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
        case Id: return tr(".wem");
        case Size: return tr("Размер");
        case Location: return tr("Где");
        case UsedBy: return tr("Используется в");
        case Status: return tr("Статус");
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

bool MediaListModel::canDropMimeData(const QMimeData* data, Qt::DropAction, int, int,
                                     const QModelIndex& parent) const {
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

}  // namespace wwgui
