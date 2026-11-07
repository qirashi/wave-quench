#pragma once

#include "target.hpp"

#include <QWidget>

class QLineEdit;
class QSortFilterProxyModel;
class QTreeView;

// The explorer widget: the opened banks and packages in one tree, with a
// filter.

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

signals:
    void selected(const Target& target);
    void play_requested(const Target& target);

private:
    void make_tree();
    void apply_filter(const QString& text);
    const Target* target_at(const QModelIndex& index) const;

    Session& session_;
    QLineEdit* filter_ = nullptr;
    ExplorerModel* model_ = nullptr;
    QSortFilterProxyModel* proxy_ = nullptr;
    QTreeView* tree_ = nullptr;
};

}  // namespace wwgui
