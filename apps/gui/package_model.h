#pragma once

#include <wwiser/package.h>

#include <QAbstractTableModel>

#include <optional>
#include <vector>

// Screen 3: entries of one table of a package, with the sounds that play
// each .wem and the edits made to it.

namespace wq::gui {

class Session;

class PackageModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column { Id, UsedBy, Language, Size, Offset, Status, ColumnCount };

    explicit PackageModel(Session& session, QObject* parent = nullptr);

    // Package index in the workspace, or nothing.
    void show(std::optional<std::size_t> package, wwiser::PackageTable table);
    std::optional<std::size_t> package() const noexcept { return package_; }
    wwiser::PackageTable table() const noexcept { return table_; }
    void refresh();

    const wwiser::PackageEntry* entry(const QModelIndex& index) const;

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

private:
    QString used_by(const wwiser::PackageEntry& entry) const;
    bool changed(const wwiser::PackageEntry& entry) const;
    bool openable(const wwiser::PackageEntry& entry) const;

    Session& session_;
    std::optional<std::size_t> package_;
    wwiser::PackageTable table_ = wwiser::PackageTable::Sounds;
    std::vector<wwiser::PackageEntry> entries_;
};

}  // namespace wq::gui
