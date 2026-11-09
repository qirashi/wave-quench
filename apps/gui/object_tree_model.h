#pragma once

#include "core/event_tree.h"

#include <QAbstractItemModel>
#include <QString>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

// Objects and what they lead to, as a tree: an event -> its actions -> the
// played object -> its children -> .wem. The roots are given (the children of
// the selected object, or the objects of a category). Children are made when
// a row is first expanded; an object that would repeat one of its parents
// isn't shown again. Sounds can be dropped on a row with one .wem (one file)
// and on a Random/Sequence, Switch or Blend container (any number): the view
// decides what they do (structure_actions::dropped).

namespace wwgui {

class Session;

class ObjectTreeModel final : public QAbstractItemModel {
    Q_OBJECT

public:
    enum Column { Name, Kind, Id, Media, Size, Bank, ColumnCount };
    enum Role {
        MediaIdRole = Qt::UserRole + 1,  // .wem id of a source row
        ChangedRole,                     // the row's .wem (or one below it) is replaced
    };

    explicit ObjectTreeModel(Session& session, QObject* parent = nullptr);
    ~ObjectTreeModel() override;

    void set_roots(std::vector<wwtools::EventNode> roots);
    void clear() { set_roots({}); }
    void refresh();  // edits: texts and marks change, rows don't

    const wwtools::EventNode* node(const QModelIndex& index) const;
    // .wem of a row: its own for a source, the only one of a sound.
    std::optional<std::int64_t> media_id(const QModelIndex& index) const;
    // Every .wem below a row, or below all rows.
    std::vector<std::int64_t> media_below(const QModelIndex& index) const;
    std::vector<std::int64_t> all_media() const;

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

    // A single .wem or other sound file among dropped data.
    static std::optional<QString> dropped_wem(const QMimeData* data);
    // Every .wem or other sound file among dropped data.
    static QStringList dropped_sounds(const QMimeData* data);

signals:
    // `object` is the row's object (nullptr for a .wem row), `media` its only
    // .wem (0 if it has several or none).
    void sounds_dropped(const wwiser::Object* object, qint64 media, const QStringList& files);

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
    // The Random/Sequence, Switch or Blend container of a row (not of a source row).
    const wwiser::Object* container(const QModelIndex& index) const;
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

    Session& session_;
    std::vector<std::unique_ptr<Item>> roots_;
};

}  // namespace wwgui
