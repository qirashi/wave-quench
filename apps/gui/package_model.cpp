#include "package_model.h"

#include "gui_text.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "core/node_text.h"

#include <algorithm>

namespace wwgui {

PackageModel::PackageModel(Session& session, QObject* parent) : QAbstractTableModel(parent), session_(session) {}

void PackageModel::show(std::optional<std::size_t> package, wwiser::PackageTable table) {
    beginResetModel();
    package_ = package;
    table_ = table;
    const auto& packages = session_.workspace().packages();
    entries_ = package && *package < packages.size() ? packages[*package].package->entries(table)
                                                     : std::vector<wwiser::PackageEntry>{};
    endResetModel();
}

void PackageModel::refresh() {
    // sizes change with replacements; the entries stay
    const auto& packages = session_.workspace().packages();
    if (!package_ || *package_ >= packages.size()) {
        return;
    }
    const auto entries = packages[*package_].package->entries(table_);
    if (entries.size() != entries_.size()) {
        show(package_, table_);
        return;
    }
    entries_ = entries;
    if (!entries_.empty()) {
        emit dataChanged(index(0, 0), index(rowCount() - 1, ColumnCount - 1));
    }
}

const wwiser::PackageEntry* PackageModel::entry(const QModelIndex& index) const {
    return index.isValid() && index.row() < rowCount() ? &entries_[static_cast<std::size_t>(index.row())] : nullptr;
}

int PackageModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(entries_.size());
}

int PackageModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QString PackageModel::used_by(const wwiser::PackageEntry& entry) const {
    if (table_ == wwiser::PackageTable::Banks) {
        // A copy of an open bank: its file name.
        if (const auto bank = session_.workspace().packed_bank(*package_, entry)) {
            return tx(Text::PackageCopyOf).arg(qs(session_.workspace().banks()[*bank].root->filename()));
        }
        const auto* names = session_.workspace().names();
        const auto* row = names ? names->row(static_cast<std::int64_t>(entry.id)) : nullptr;
        return row && row->hashname ? qs(*row->hashname) : QString();
    }
    const auto owners = session_.workspace().media_owners(static_cast<std::int64_t>(entry.id));
    if (owners.empty()) {
        return {};
    }
    const auto& owner = *owners.front();
    auto name = wwtools::object_name(owner);
    QString text = name.empty() ? QStringLiteral("%1 · %2").arg(qs(wwtools::object_kind(owner)),
                                                                qs(owner.root().filename()))
                                : qs(name);
    if (owners.size() > 1) {
        text += tx(Text::CommonAndMore).arg(owners.size() - 1);
    }
    return text;
}

bool PackageModel::changed(const wwiser::PackageEntry& entry) const {
    if (table_ == wwiser::PackageTable::Banks) {
        return session_.workspace().packed_copy_changed(*package_, entry);
    }
    const auto& changes = session_.workspace().changes();
    return std::ranges::any_of(changes, [&](const wwtools::Change& change) {
        return change.kind == wwtools::ChangeKind::Media && change.file.kind == wwtools::FileKind::Package &&
               change.file.index == package_ && change.location.id == static_cast<std::int64_t>(entry.id) &&
               change.location.language == entry.language_id;
    });
}

QVariant PackageModel::data(const QModelIndex& index, int role) const {
    const auto* item = entry(index);
    if (!item) {
        return {};
    }
    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case Id: return QString::number(item->id);
            case UsedBy: return used_by(*item);
            case Language:
                return qs(session_.workspace().language_name({wwtools::FileKind::Package, *package_},
                                                             item->language_id));
            case Size: return qs(wwtools::size_text(item->size));
            case Offset: return item->offset != 0 ? QStringLiteral("0x") + QString::number(item->offset, 16).toUpper()
                                                  : QString();
            case Status:
                if (!changed(*item)) {
                    return QString();
                }
                return table_ == wwiser::PackageTable::Banks ? tx(Text::PackageToBeUpdated) : tx(Text::CommonReplaced);
            default: return {};
        }
    }
    if (role == Qt::UserRole) {  // sorting
        switch (index.column()) {
            case Id: return QVariant::fromValue(item->id);
            case Size: return QVariant::fromValue(item->size);
            case Offset: return QVariant::fromValue(item->offset);
            default: return data(index, Qt::DisplayRole);
        }
    }
    if (role == Qt::ForegroundRole) {
        if (index.column() == Status || (index.column() == Id && changed(*item))) {
            return colors::modified();
        }
        if (index.column() == Offset || index.column() == Size || index.column() == Language) {
            return colors::muted();
        }
    }
    if (role == Qt::FontRole && (index.column() == Id || index.column() == Offset || index.column() == Size)) {
        return monoFont();
    }
    if (role == Qt::TextAlignmentRole && (index.column() == Size || index.column() == Offset)) {
        return QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter);
    }
    return {};
}

QVariant PackageModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    switch (section) {
        case Id: return tx(Text::CommonID);
        case UsedBy: return table_ == wwiser::PackageTable::Banks ? tx(Text::CommonName) : tx(Text::CommonUsedIn);
        case Language: return tx(Text::CommonLanguage);
        case Size: return tx(Text::CommonSize);
        case Offset: return tx(Text::CommonOffset);
        case Status: return tx(Text::CommonStatus);
        default: return {};
    }
}

}  // namespace wwgui
