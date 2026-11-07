#pragma once

#include "target.hpp"

#include <QWidget>

#include <array>

class QLineEdit;
class QSortFilterProxyModel;
class QStackedWidget;
class QTabBar;
class QTreeView;

// The explorer widget: banks and packages as trees, with a filter.

namespace wwgui {

class ExplorerModel;
class Session;

class ExplorerView final : public QWidget {
    Q_OBJECT

public:
    explicit ExplorerView(Session& session, QWidget* parent = nullptr);

    void rebuild();
    void refresh();
    // Shows the object in the banks tree, opening its parents.
    void reveal(const wwiser::Object& object);

signals:
    void selected(const Target& target);
    void play_requested(const Target& target);

private:
    QTreeView* make_tree(int page);
    void apply_filter(const QString& text);
    void current_changed(int page, const QModelIndex& index);
    QTreeView* current_tree() const;

    Session& session_;
    QTabBar* tabs_ = nullptr;
    QLineEdit* filter_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    std::array<ExplorerModel*, 2> models_{};
    std::array<QSortFilterProxyModel*, 2> proxies_{};
    std::array<QTreeView*, 2> trees_{};
};

}  // namespace wwgui
