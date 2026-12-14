#include "contents_graph.h"

#include "object_tree_model.h"

#include <QApplication>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyleOptionGraphicsItem>

#include <cmath>

namespace wq::gui {
namespace {

constexpr int kNodeLimit = 600;
constexpr int kMaxDepth = 40;
constexpr int kNodeWidth = 180;
constexpr int kLabelWidth = 140;
constexpr qreal kMinimumScale = 0.02;
constexpr qreal kMaximumScale = 4;

// Draw a fresh pixmap at the current zoom and screen resolution.
class GraphIcon final : public QGraphicsItem {
public:
    GraphIcon(const QIcon& icon, QGraphicsItem* parent) : QGraphicsItem(parent), icon_(icon) {}

    QRectF boundingRect() const override { return {0, 0, 20, 20}; }

    void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override {
        const qreal scale = QStyleOptionGraphicsItem::levelOfDetailFromTransform(painter->worldTransform());
        const int size =
            qBound(12, qRound(boundingRect().width() * scale * painter->device()->devicePixelRatioF()), 64);
        const auto pixmap = icon_.pixmap(QSize(size, size), 1.0);
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->drawPixmap(boundingRect(), pixmap, QRectF(pixmap.rect()));
    }

private:
    QIcon icon_;
};

}  // namespace

class ContentsGraph::Node final : public QGraphicsPathItem {
public:
    enum { Type = UserType + 1 };

    explicit Node(const QModelIndex& index)
        : index_(index), name_(new QGraphicsSimpleTextItem(this)), kind_(new QGraphicsSimpleTextItem(this)) {
        QPainterPath shape;
        shape.addRoundedRect(QRectF(0, -25, kNodeWidth, 50), 7, 7);
        setPath(shape);
        setPen(QPen(Qt::black, 2));  // Reserve room for the selected outline in boundingRect().
        setFlag(ItemIsSelectable);
        auto* icon = new GraphIcon(index.data(Qt::DecorationRole).value<QIcon>(), this);
        icon->setPos(8, -10);
        name_->setPos(34, -22);
        kind_->setPos(34, 0);
    }

    int type() const override { return Type; }
    QModelIndex index() const { return index_; }

    void refresh(const QPalette& palette, const QFont& font, const QFontMetrics& metrics) {
        const auto row = index();
        if (!row.isValid()) {
            return;
        }
        const auto name = row.data().toString();
        const auto kind = row.siblingAtColumn(ObjectTreeModel::Kind);
        const auto color = kind.data(Qt::ForegroundRole).value<QColor>();
        border_ = palette.color(QPalette::Mid);
        highlight_ = palette.color(QPalette::Highlight);
        setBrush(palette.brush(QPalette::Window));
        name_->setFont(font);
        name_->setBrush(palette.brush(QPalette::Text));
        name_->setText(metrics.elidedText(name, Qt::ElideMiddle, kLabelWidth));
        kind_->setFont(font);
        kind_->setBrush(color.isValid() ? QBrush(color) : palette.brush(QPalette::Text));
        kind_->setText(metrics.elidedText(kind.data().toString(), Qt::ElideRight, kLabelWidth));
        const auto media = row.siblingAtColumn(ObjectTreeModel::Media).data().toString();
        setToolTip(media.isEmpty() ? name : name + QLatin1Char('\n') + media);
    }

    void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override {
        painter->setPen(QPen(isSelected() ? highlight_ : border_, isSelected() ? 2 : 1));
        painter->setBrush(brush());
        painter->drawPath(path());
    }

private:
    QPersistentModelIndex index_;
    QGraphicsSimpleTextItem* name_;
    QGraphicsSimpleTextItem* kind_;
    QColor border_;
    QColor highlight_;
};

ContentsGraph::ContentsGraph(QWidget* parent) : QGraphicsView(parent) {
    setScene(new QGraphicsScene(this));
    viewport()->setCursor(Qt::OpenHandCursor);
    viewport()->setAutoFillBackground(false);
    setRenderHint(QPainter::Antialiasing);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setTransformationAnchor(NoAnchor);
    setResizeAnchor(AnchorViewCenter);
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this,
            [this](const QPoint& pos) { emit menu_requested(index_at(pos), viewport()->mapToGlobal(pos)); });
}

void ContentsGraph::show_model(const ObjectTreeModel* model, const QModelIndex& current) {
    nodes_.clear();
    edges_.clear();
    more_ = nullptr;
    scene()->clear();
    needs_fit_ = false;
    resetTransform();
    if (!model) {
        return;
    }

    int next_row = 0;
    bool truncated = false;
    const auto add = [&](const auto& self, const QModelIndex& index, int depth) -> QPointF {
        const int first = next_row;
        auto* node = new Node(index);
        nodes_.append(node);
        QList<QPointF> children;
        const int count = model->rowCount(index);
        for (int row = 0; row < count; ++row) {
            if (nodes_.size() == kNodeLimit || depth == kMaxDepth) {
                truncated = true;
                break;
            }
            children << self(self, model->index(row, 0, index), depth + 1);
        }
        if (children.isEmpty()) {
            ++next_row;
        }
        const QPointF origin(depth * 210.0, (first + next_row - 1) * 34.0);
        for (const auto& child : children) {
            QPainterPath path(origin + QPointF(kNodeWidth, 0));
            path.cubicTo(origin + QPointF(195, 0), child - QPointF(15, 0), child);
            edges_.append(scene()->addPath(path));
        }
        node->setPos(origin);
        scene()->addItem(node);
        return origin;
    };
    const int count = model->rowCount();
    for (int row = 0; row < count; ++row) {
        if (nodes_.size() == kNodeLimit) {
            truncated = true;
            break;
        }
        add(add, model->index(row, 0), 0);
    }
    if (truncated) {
        const auto label =
            nodes_.size() == kNodeLimit ? QStringLiteral("%1+ ...").arg(kNodeLimit) : QStringLiteral("…");
        more_ = scene()->addSimpleText(label);
        more_->setPos(0, next_row * 68);
    }
    select_index(current);
    refresh();
    bounds_ = scene()->itemsBoundingRect().adjusted(-20, -20, 20, 20);
    scene()->setSceneRect(bounds_.adjusted(-100000, -100000, 100000, 100000));
    needs_fit_ = !nodes_.isEmpty();
    fit_graph();
}

void ContentsGraph::select_index(const QModelIndex& index) {
    const auto first_column = index.siblingAtColumn(0);
    for (auto* node : nodes_) {
        node->setSelected(first_column.isValid() && node->index() == first_column);
    }
}

void ContentsGraph::refresh() {
    const auto colors = QApplication::palette();
    const auto metrics = fontMetrics();
    for (auto* node : nodes_) {
        node->refresh(colors, font(), metrics);
    }
    const QPen line(colors.color(QPalette::Mid));
    for (auto* edge : edges_) {
        edge->setPen(line);
    }
    if (more_) {
        more_->setFont(font());
        more_->setBrush(colors.brush(QPalette::Text));
    }
}

void ContentsGraph::changeEvent(QEvent* event) {
    QGraphicsView::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange ||
        event->type() == QEvent::FontChange) {
        refresh();
    }
}

void ContentsGraph::showEvent(QShowEvent* event) {
    QGraphicsView::showEvent(event);
    fit_graph();
}

void ContentsGraph::resizeEvent(QResizeEvent* event) {
    QGraphicsView::resizeEvent(event);
    fit_graph();
}

void ContentsGraph::fit_graph() {
    if (needs_fit_ && isVisible() && viewport()->width() > 5 && viewport()->height() > 5) {
        needs_fit_ = false;
        fitInView(bounds_, Qt::KeepAspectRatio);
        if (transform().m11() > kMaximumScale) {
            const qreal factor = kMaximumScale / transform().m11();
            scale(factor, factor);
            centerOn(bounds_.center());
        }
        minimum_scale_ = qMin(kMinimumScale, transform().m11());
    }
}

void ContentsGraph::wheelEvent(QWheelEvent* event) {
    const int angle = event->angleDelta().y();
    const int delta = angle != 0 ? angle : event->pixelDelta().y();
    if (delta != 0) {
        const auto pos = event->position().toPoint();
        const auto before = mapToScene(pos);
        const qreal current = transform().m11();
        const qreal target = qBound(minimum_scale_, current * std::pow(1.0015, delta), kMaximumScale);
        scale(target / current, target / current);
        centerOn(mapToScene(viewport()->rect().center()) + before - mapToScene(pos));
    }
    event->accept();
}

QModelIndex ContentsGraph::index_at(const QPoint& pos) const {
    for (auto* item = itemAt(pos); item; item = item->parentItem()) {
        if (const auto* node = qgraphicsitem_cast<Node*>(item)) {
            return node->index();
        }
    }
    return {};
}

void ContentsGraph::mousePressEvent(QMouseEvent* event) {
    if (drag_button_ == Qt::NoButton && (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton)) {
        drag_button_ = event->button();
        moved_ = false;
        start_ = last_ = event->position().toPoint();
        viewport()->setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QGraphicsView::mousePressEvent(event);
}

void ContentsGraph::mouseMoveEvent(QMouseEvent* event) {
    if (drag_button_ == Qt::NoButton) {
        QGraphicsView::mouseMoveEvent(event);
        return;
    }
    const auto pos = event->position().toPoint();
    if (moved_ || (pos - start_).manhattanLength() >= QApplication::startDragDistance()) {
        moved_ = true;
        const auto delta = pos - last_;
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
        last_ = pos;
    }
    event->accept();
}

void ContentsGraph::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != drag_button_) {
        QGraphicsView::mouseReleaseEvent(event);
        return;
    }
    drag_button_ = Qt::NoButton;
    viewport()->setCursor(Qt::OpenHandCursor);
    event->accept();
    if (!moved_ && event->button() == Qt::LeftButton) {
        emit clicked(index_at(event->position().toPoint()));
    }
}

void ContentsGraph::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        event->accept();
        emit activated(index_at(event->position().toPoint()));
        return;
    }
    QGraphicsView::mouseDoubleClickEvent(event);
}

}  // namespace wq::gui
