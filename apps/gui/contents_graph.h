#pragma once

#include <QGraphicsView>
#include <QModelIndex>

class QGraphicsPathItem;
class QGraphicsSimpleTextItem;

namespace wq::gui {

class ObjectTreeModel;

class ContentsGraph final : public QGraphicsView {
    Q_OBJECT

public:
    explicit ContentsGraph(QWidget* parent);
    void show_model(const ObjectTreeModel* model, const QModelIndex& current = {});
    void select_index(const QModelIndex& index);
    void refresh();

signals:
    void clicked(const QModelIndex& index);
    void activated(const QModelIndex& index);
    void menu_requested(const QModelIndex& index, const QPoint& global_pos);

protected:
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    class Node;
    QModelIndex index_at(const QPoint& pos) const;
    void fit_graph();

    QList<Node*> nodes_;
    QList<QGraphicsPathItem*> edges_;
    QGraphicsSimpleTextItem* more_ = nullptr;
    QRectF bounds_;
    qreal minimum_scale_ = 0.02;
    bool needs_fit_ = false;
    bool moved_ = false;
    Qt::MouseButton drag_button_ = Qt::NoButton;
    QPoint start_;
    QPoint last_;
};

}  // namespace wq::gui
