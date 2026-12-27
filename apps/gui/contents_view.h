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

class BankReparse;

class ContentsGraph;
class MediaListModel;
class ObjectTreeModel;
class RecentPage;
class PackageModel;
class Session;

class ContentsView final : public QWidget {
    Q_OBJECT

public:
    explicit ContentsView(Session& session, QWidget* parent = nullptr);

    QList<QWidget*> title_widgets();
    void show_target(const Target& target);
    void update_title();
    void update_recent();
    void reveal(const Target& target);
    const Target& target() const { return target_; }
    void rebuild();  // files changed: the old rows are gone
    void rebind(const BankReparse& banks);
    void refresh();  // edits
    void refresh_language();

signals:
    void selected(const Target& target);
    void opened(const Target& target);
    void play_requested(const Target& target);
    void recent_requested(const QString& path);
    void name_bases_requested();
    void name_bases_changed();

private:
    void open_bank(const Target& entry);
    QTreeView* make_tree();
    QTableView* make_table(QAbstractItemModel* model);
    std::optional<Target> row_target(const QModelIndex& index) const;
    QAbstractItemView* current_view() const;
    QModelIndex current_index() const;
    void row_clicked(const QModelIndex& index);
    void update_details(const QModelIndex& index);
    void activate_row(const QModelIndex& index);
    void add_play_shortcut(QWidget& view);
    void context_menu(const QModelIndex& index, const QPoint& global_pos);
    void add_structure_actions(QMenu& menu, const wwiser::Object& object);
    void go_up();
    void update_graph();

    Session& session_;
    Target target_;
    std::size_t streamed_found_ = 0;
    std::size_t streamed_total_ = 0;
    QLabel* title_ = nullptr;
    QToolButton* expand_ = nullptr;
    bool all_expanded_ = false;
    QToolButton* graph_button_ = nullptr;
    ContentsGraph* graph_ = nullptr;
    QStackedWidget* tree_page_ = nullptr;
    QLabel* details_ = nullptr;
    QToolButton* up_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QLabel* empty_ = nullptr;
    RecentPage* recent_ = nullptr;
    QTreeView* tree_ = nullptr;
    ObjectTreeModel* tree_model_ = nullptr;
    QTableView* media_table_ = nullptr;
    MediaListModel* media_model_ = nullptr;
    QTableView* package_table_ = nullptr;
    PackageModel* package_model_ = nullptr;
    QSortFilterProxyModel* package_proxy_ = nullptr;
};

}  // namespace wq::gui
