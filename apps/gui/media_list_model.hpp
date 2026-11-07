#pragma once

#include "core/changes.hpp"

#include <QAbstractTableModel>

#include <cstdint>
#include <vector>

// A list of .wem copies (those of a bank, those it streams, or the separate
// files): size, the file they are in, who plays them and whether they are
// replaced. A .wem or another sound dropped on a row replaces it.

namespace wwgui {

class Session;

class MediaListModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column { Id, Size, Location, UsedBy, Status, ColumnCount };

    explicit MediaListModel(Session& session, QObject* parent = nullptr);

    void set_media(std::vector<wwtools::MediaLocation> media);
    void refresh();
    const wwtools::MediaLocation* location(const QModelIndex& index) const;
    std::vector<std::int64_t> ids() const;

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    QStringList mimeTypes() const override;
    Qt::DropActions supportedDropActions() const override;
    bool canDropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                         const QModelIndex& parent) const override;
    bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                      const QModelIndex& parent) override;

signals:
    void media_dropped(std::int64_t id, const QString& file);

private:
    QString used_by(std::int64_t id) const;

    Session& session_;
    std::vector<wwtools::MediaLocation> media_;
};

}  // namespace wwgui
