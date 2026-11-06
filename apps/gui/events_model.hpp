#pragma once

#include "core/event_tree.hpp"

#include <QAbstractItemModel>
#include <QString>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

// Events of the loaded banks as a tree: event -> actions -> played object
// -> children -> .wem. Children are made when a row is first expanded; an
// object that would repeat one of its parents isn't shown again.

namespace wwgui {

class Session;

class EventsModel final : public QAbstractItemModel {
    Q_OBJECT

public:
    enum Column { Name, Kind, Id, Media, Size, Bank, ColumnCount };
    enum Role {
        MediaIdRole = Qt::UserRole + 1,  // .wem id of a source row
        ChangedRole,                     // the row's .wem (or one below an event) is replaced
        HasMediaRole,                    // an event plays some .wem
        BankRole,                        // bank file name
        SearchRole,                      // text the filter looks in
    };

    explicit EventsModel(Session& session, QObject* parent = nullptr);
    ~EventsModel() override;

    void rebuild();  // files changed
    void refresh();  // edits: texts and marks change, rows don't

    const wwtools::EventNode* node(const QModelIndex& index) const;
    // .wem of a row: its own for a source, the only one of a sound.
    std::optional<std::int64_t> media_id(const QModelIndex& index) const;
    // Every .wem below a row.
    std::vector<std::int64_t> media_below(const QModelIndex& index) const;

    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    QModelIndex parent(const QModelIndex& child) const override;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    bool hasChildren(const QModelIndex& parent = {}) const override;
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
    struct Item {
        wwtools::EventNode node;
        Item* parent = nullptr;
        int row = 0;
        std::vector<std::unique_ptr<Item>> children;
        bool populated = false;
        std::optional<std::vector<std::int64_t>> media;  // .wem below, unique
    };

    Item* item(const QModelIndex& index) const;
    void populate(Item& item) const;
    const std::vector<std::int64_t>& media_of(Item& item) const;
    bool repeats_parent(const Item& item, const wwiser::Object* object) const;
    bool changed(Item& item) const;
    QString name_text(const Item& item) const;
    QString kind_text(const Item& item) const;
    QVariant display(Item& item, int column) const;
    QVariant foreground(Item& item, int column) const;
    QString tooltip(const Item& item) const;
    void refresh_rows(const QModelIndex& parent);
    static std::optional<QString> dropped_wem(const QMimeData* data);

    Session& session_;
    std::vector<std::unique_ptr<Item>> roots_;
};

}  // namespace wwgui
