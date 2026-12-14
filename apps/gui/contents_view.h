#pragma once

#include "target.h"

#include <QList>
#include <QWidget>

#include <optional>

class QAbstractItemModel;
class QAbstractItemView;
class QLabel;
class QMenu;
class QModelIndex;
class QSortFilterProxyModel;
class QStackedWidget;
class QTableView;
class QToolButton;
class QTreeView;

// The contents of the selected thing: the children
// of an object down to the .wem, the objects of a category, the .wem of a
// bank or the entries of a package. A click shows a row in the property
// editor, a double click opens it, Space plays it, a .wem dropped on a row
// replaces it.

namespace wq::gui {

class MediaListModel;
class ObjectTreeModel;
class PackageModel;
class Session;

class ContentsView final : public QWidget {
    Q_OBJECT

public:
    explicit ContentsView(Session& session, QWidget* parent = nullptr);

    QList<QWidget*> title_widgets();
    void show_target(const Target& target);
    void update_title();
    void reveal(const Target& target);
    const Target& target() const { return target_; }
    void rebuild();  // files changed: the old rows are gone
    void refresh();  // edits
    void refresh_language();

signals:
    void selected(const Target& target);
    void opened(const Target& target);
    void play_requested(const Target& target);

private:
    void open_bank(const Target& entry);
    QTreeView* make_tree();
    QTableView* make_table(QAbstractItemModel* model);
    std::optional<Target> row_target(const QModelIndex& index) const;
    QAbstractItemView* current_view() const;
    QModelIndex current_index() const;
    void row_clicked(const QModelIndex& index);
    void context_menu(const QPoint& position);
    void add_structure_actions(QMenu& menu, const wwiser::Object& object);
    void go_up();

    Session& session_;
    Target target_;
    std::size_t streamed_found_ = 0;
    std::size_t streamed_total_ = 0;
    QLabel* title_ = nullptr;
    QToolButton* expand_ = nullptr;
    QToolButton* collapse_ = nullptr;
    QToolButton* up_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QLabel* empty_ = nullptr;
    QTreeView* tree_ = nullptr;
    ObjectTreeModel* tree_model_ = nullptr;
    QTableView* media_table_ = nullptr;
    MediaListModel* media_model_ = nullptr;
    QTableView* package_table_ = nullptr;
    PackageModel* package_model_ = nullptr;
    QSortFilterProxyModel* package_proxy_ = nullptr;
};

}  // namespace wq::gui
