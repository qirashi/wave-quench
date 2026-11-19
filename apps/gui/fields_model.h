#pragma once

#include <QAbstractItemModel>

#include <unordered_map>

#include <wwiser/node.h>

// Every node under a bank or an object as wwiser reads it (objects, lists,
// fields and the parts of fields), with type, offset and value. Edited
// values are marked.

namespace wq::gui {

class Session;

class FieldsModel final : public QAbstractItemModel {
    Q_OBJECT

public:
    enum Column { Name, Type, Offset, Value, ColumnCount };

    explicit FieldsModel(Session& session, QObject* parent = nullptr);

    // A bank or an object of one; nullptr empties the tree.
    void set_root(const wwiser::Node* root);
    const wwiser::Node* root() const noexcept { return root_; }
    void refresh();

    const wwiser::Node* node(const QModelIndex& index) const;  // nullptr for a part of a field
    wwiser::FieldRef value(const QModelIndex& index) const;    // a field or a part; empty for other nodes
    QModelIndex index_of(const wwiser::Node* target) const;

    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    QModelIndex parent(const QModelIndex& child) const override;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

private:
    const wwiser::Node& parent_node(const QModelIndex& parent) const;
    int row_of(const wwiser::Node& node) const;
    QVariant display(const wwiser::Node& node, int column) const;
    QVariant display_part(const wwiser::FieldRef& part, int column) const;
    QVariant foreground(const QModelIndex& index) const;
    void refresh_rows(const QModelIndex& parent);

    Session& session_;
    const wwiser::Node* root_ = nullptr;
    mutable std::unordered_map<const wwiser::Node*, int> rows_;
};

}  // namespace wq::gui
