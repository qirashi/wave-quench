#pragma once

#include "target.h"

#include "core/changes.h"

#include <QAbstractItemModel>
#include <QIcon>

#include <memory>
#include <vector>

// The explorer's tree: the opened folders with
// their subfolders (files opened by themselves on top), banks and the packages
// they stream from side by side.
// - bank -> categories (events, sound hierarchy, music, buses, other), the
//   .wem it keeps and those it streams -> objects -> their children;
// - package -> tables (sounds, banks, externals);
// - loose .wem at the end.
// Objects are added when their parent is first expanded.

namespace wq::gui {

class BankReparse;

class Session;

class ExplorerModel final : public QAbstractItemModel {
    Q_OBJECT

public:
    enum Column { Name, Count, ColumnCount };
    static constexpr int SearchRole = Qt::UserRole + 1;

    struct Folder;

    explicit ExplorerModel(Session& session, QObject* parent = nullptr);
    ~ExplorerModel() override;

    void rebuild();  // files changed
    void rebind(const BankReparse& banks);
    void refresh();  // marks of edited files
    void refresh_language();

    const Target* target(const QModelIndex& index) const;
    QModelIndex index_of(const Target& target);
    // The open files a row stands for: a bank, a package, every file of a
    // folder, the loose .wem; none for the rows inside a file.
    std::vector<wq::FileRef> files(const QModelIndex& index) const;
    // A folder or a file: the rows of what is opened, not of what is inside.
    bool holds_files(const QModelIndex& index) const;
    // The file of the row, or one of a folder, has unsaved changes.
    bool in_changed_file(const QModelIndex& index) const;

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
        QString tooltip;
        Item* parent = nullptr;
        int row = 0;
        std::vector<std::unique_ptr<Item>> children;
        bool populated = true;  // false: object rows, filled on first use
    };

    Item& add(Item& parent, Target target, QString text, QIcon icon, QString count = {}) const;
    void add_files(Item& root);
    void add_folder(Item& item, Folder& folder);
    void add_file(Item& parent, wq::FileRef file);
    void add_bank(Item& parent, std::size_t index);
    void add_package(Item& parent, std::size_t index);
    QString packed_banks_text(std::size_t package) const;
    void populate(Item& item) const;
    Item* item(const QModelIndex& index) const;
    QModelIndex index_of(const Item& item) const;
    // The object's parents are added on the way; invalid if absent.
    QModelIndex index_of(const wwiser::Object& object);
    Item* find_file_row(Item& parent, const Target& target) const;
    bool changed(const Item& item) const;
    void refresh_files(const Item& parent);
    void refresh_branch(Item& parent);
    void collect_files(const Item& entry, std::vector<wq::FileRef>& files) const;

    Session& session_;
    std::unique_ptr<Item> root_;
};

}  // namespace wq::gui
