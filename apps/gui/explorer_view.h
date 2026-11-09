#pragma once

#include "target.h"

#include "core/changes.h"

#include <QWidget>

#include <vector>

class QLineEdit;
class QSortFilterProxyModel;
class QTreeView;

// The explorer widget: the opened banks and packages in one tree, with a
// filter. Selected files and folders are closed from the context menu or
// with Delete.

namespace wwgui {

class ExplorerModel;
class Session;

class ExplorerView final : public QWidget {
    Q_OBJECT

public:
    explicit ExplorerView(Session& session, QWidget* parent = nullptr);

    void rebuild();
    void refresh();
    // Shows the object in the tree, opening its parents.
    void reveal(const wwiser::Object& object);
    // The files of the selected rows; those with unsaved changes stay open
    // and are told about.
    void close_selected();
    void focus_filter();

signals:
    void selected(const Target& target);
    void play_requested(const Target& target);

private:
    void make_tree();
    void apply_filter(const QString& text);
    const Target* target_at(const QModelIndex& index) const;
    std::vector<wwtools::FileRef> selected_files() const;
    void show_menu(const QPoint& at);

    Session& session_;
    QLineEdit* filter_ = nullptr;
    ExplorerModel* model_ = nullptr;
    QSortFilterProxyModel* proxy_ = nullptr;
    QTreeView* tree_ = nullptr;
};

}  // namespace wwgui
