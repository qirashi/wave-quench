#pragma once

#include "target.hpp"

#include <QAbstractItemModel>
#include <QIcon>

#include <memory>
#include <vector>

// The explorer's trees, as Wwise's Project Explorer:
// - banks: folder -> bank -> categories (events, sound hierarchy, music,
//   buses, other, .wem) -> objects -> their children; loose .wem at the end;
// - packages: package -> tables (sounds, banks, externals).
// Objects are added when their parent is first expanded.

namespace wwgui {

class Session;

class ExplorerModel final : public QAbstractItemModel {
    Q_OBJECT

public:
    enum class Mode : std::uint8_t { Banks, Packages };
    enum Column { Name, Count, ColumnCount };
    static constexpr int SearchRole = Qt::UserRole + 1;

    ExplorerModel(Session& session, Mode mode, QObject* parent = nullptr);
    ~ExplorerModel() override;

    void rebuild();  // files changed
    void refresh();  // marks of edited files

    const Target* target(const QModelIndex& index) const;
    // The row of an object, its parents added on the way; invalid if absent.
    QModelIndex index_of(const wwiser::Object& object);

    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    QModelIndex parent(const QModelIndex& child) const override;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    bool hasChildren(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;

private:
    struct Item {
        Target target;
        QString text;
        QString count;
        QIcon icon;
        Item* parent = nullptr;
        int row = 0;
        std::vector<std::unique_ptr<Item>> children;
        bool populated = true;  // false: object rows, filled on first use
    };

    Item& add(Item& parent, Target target, QString text, QIcon icon, QString count = {}) const;
    void add_banks(Item& root);
    void add_bank(Item& parent, std::size_t index);
    void add_packages(Item& root);
    void populate(Item& item) const;
    Item* item(const QModelIndex& index) const;
    QModelIndex index_of(const Item& item) const;
    bool changed(const Item& item) const;

    Session& session_;
    Mode mode_;
    std::unique_ptr<Item> root_;
};

}  // namespace wwgui
