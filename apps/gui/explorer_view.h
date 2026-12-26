#pragma once

#include "target.h"

#include "core/changes.h"

#include <QWidget>

#include <vector>

class QActionGroup;
class QLineEdit;
class QToolButton;
class QTreeView;

// The explorer widget: the opened banks and packages in one tree, with a
// filter and its menu (all or changed files, where to search). Selected files and folders are closed from the context
// menu or with Delete.

namespace wq::gui {

class BankReparse;

class ExplorerFilter;
class ExplorerModel;
class Session;

class ExplorerView final : public QWidget {
    Q_OBJECT

public:
    explicit ExplorerView(Session& session, QWidget* parent = nullptr);

    void rebuild();
    void rebind(const BankReparse& banks);
    void refresh();
    void refresh_language();
    // Shows the object in the tree, opening its parents.
    void reveal(const Target& target);
    void clear_selection();
    // The files of the selected rows; those with unsaved changes stay open
    // and are told about.
    void close_selected();
    void focus_filter();

signals:
    void selected(const Target& target);
    void play_requested(const Target& target);

private:
    void make_tree();
    QToolButton* make_filter_button();
    void apply_filter();
    void expand_folders(const QModelIndex& parent);
    const Target* target_at(const QModelIndex& index) const;
    std::vector<wq::FileRef> selected_files() const;
    bool is_file_row(const QModelIndex& index) const;
    void limit_selection();
    void show_menu(const QPoint& at);

    Session& session_;
    QLineEdit* filter_ = nullptr;
    QToolButton* filters_ = nullptr;
    QActionGroup* show_ = nullptr;
    QActionGroup* scope_ = nullptr;
    ExplorerModel* model_ = nullptr;
    ExplorerFilter* proxy_ = nullptr;
    QTreeView* tree_ = nullptr;
};

}  // namespace wq::gui
