#pragma once

#include <QAbstractItemModel>

#include <unordered_map>

namespace wwiser {
class Node;
class Root;
}  // namespace wwiser

// Screen 2: every node of one bank as wwiser reads it (objects, lists,
// fields), with type, offset and value. Edited fields are marked.

namespace wwgui {

class Session;

class TreeModel final : public QAbstractItemModel {
    Q_OBJECT

public:
    enum Column { Name, Type, Offset, Value, ColumnCount };

    explicit TreeModel(Session& session, QObject* parent = nullptr);

    void set_bank(const wwiser::Root* bank);
    const wwiser::Root* bank() const noexcept { return bank_; }
    void refresh();

    const wwiser::Node* node(const QModelIndex& index) const;
    QModelIndex index_of(const wwiser::Node* node) const;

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
    QVariant foreground(const wwiser::Node& node, int column) const;
    void refresh_rows(const QModelIndex& parent);

    Session& session_;
    const wwiser::Root* bank_ = nullptr;
    mutable std::unordered_map<const wwiser::Node*, int> rows_;
};

}  // namespace wwgui
