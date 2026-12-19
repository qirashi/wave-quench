#pragma once

#include "core/rtpc.h"
#include "core/value_spec.h"

#include <QString>
#include <QWidget>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

class QMenu;
class QTreeWidgetItem;

// Curves drawn as the authoring tool draws them: a value (Y) against a game
// parameter (X), each segment in the shape of its first point, the ends
// held outside. The points of the active curve are dragged to edit them,
// written through the session when the mouse is let go; a right click on a
// point chooses the shape of the segment that starts there. The end points
// keep their X: the curve holds them outside. A double click adds a point
// between the ends, Delete or the menu removes an inner one: structure
// edits, after which the page is made anew. When X is a game parameter, a
// line marks the value the player plays with (Session::game_parameter);
// dragged, or clicked under the plot, it sets that value in the player.

namespace wq::gui {

class Session;

struct GraphCurve {
    QString name;
    wq::Curve curve;
    const wq::ValueSpec* spec = nullptr;  // how Y is shown and its range; nullptr: any number
    // For curves stored in plugin data, replace `count` points at `index` with an optional point.
    using Edit = std::function<bool(std::size_t index, std::size_t count, std::optional<wq::CurvePoint>)>;
    Edit edit{};
};

class CurveGraph final : public QWidget {
    Q_OBJECT

public:
    explicit CurveGraph(Session& session, QWidget* parent = nullptr);

    // `parameter`: the game parameter of X, 0 none.
    void set_axes(const QString& x_name, const QString& y_name, std::int64_t parameter = 0);
    // `active`: the curve whose points are edited, -1 none.
    void set_curves(std::vector<GraphCurve> curves, int active);
    // A point of the active curve shown chosen, -1 none.
    void set_chosen_point(int point);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void curve_chosen(int curve);  // a point of another curve was clicked
    void point_chosen(int point);  // a point of the active curve was clicked

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    struct Range {
        double min = 0;
        double max = 1;
    };
    struct PointRef {
        int curve = -1;
        int point = -1;
    };
    struct Drag {
        int point = -1;
        double x = 0;
        double y = 0;
        bool moved = false;
    };

    QRectF plot() const;
    QPointF to_screen(double x, double y) const;
    double x_at(double screen) const;
    double y_at(double screen) const;
    void fit_view();
    std::optional<PointRef> point_at(const QPointF& pos) const;
    bool draggable(int point) const;
    // Where the point being dragged may go: between its neighbours, the end
    // points up and down only; Y in the view and the range of its value.
    void drag_to(const QPointF& pos);
    void write_drag();
    // Where a point added at `pos` goes: before which point, and its X and
    // Y, inside the neighbours and the range of the value.
    struct NewPoint {
        std::size_t index = 0;
        double x = 0;
        double y = 0;
    };
    std::optional<NewPoint> new_point_at(const QPointF& pos) const;
    void add_point(const NewPoint& point);
    bool removable(int point) const;
    void remove_point(int point);
    // A structure edit replaced the bank: the points of the old one are gone.
    void forget_curves();
    void point_menu(int point, const QPoint& at);
    void edit_coordinate(int point, bool x);
    void add_shapes(QMenu& menu, int point) const;
    QColor curve_color(int curve) const;
    void draw_grid(QPainter& painter) const;
    void draw_curve(QPainter& painter, int curve) const;
    void draw_points(QPainter& painter) const;
    void draw_legend(QPainter& painter) const;
    void draw_value(QPainter& painter) const;
    void draw_parameter(QPainter& painter) const;
    std::optional<double> parameter_x() const;  // the value in the view; nullopt without one
    bool near_parameter(const QPointF& pos) const;
    void ask_parameter(const QPointF& pos);

    Session& session_;
    QString x_name_;
    QString y_name_;
    std::vector<GraphCurve> curves_;
    int active_ = -1;
    int chosen_ = -1;  // a point of the active curve
    int hover_ = -1;   // the same
    Range x_;
    Range y_;
    std::optional<Drag> drag_;
    std::int64_t parameter_ = 0;
    std::optional<double> parameter_value_;
    bool parameter_drag_ = false;
};

// ---------------------------------------------------------------- curves of a table

class ValueTable;

// A curve of a page (curves_block).
struct CurveEntry {
    GraphCurve graph;
    int group = 0;  // drawn together with the other curves of its group
    QString x_name;
    QString y_name;
    std::int64_t parameter = 0;  // the game parameter of X; 0: none (a modulator)
};

// The curve and point chosen on a page of an object, kept while the page
// is made anew after an edit.
struct CurveChoice {
    std::int64_t object = 0;
    int curve = 0;
    int point = -1;
};

// The row of curve `index` of the page; its points are rows under it.
void mark_curve_row(QTreeWidgetItem* row, int index);

// The rows of the points of curve `index` under its row: X, the shape from
// the point and Y in the units of `spec`, each edited in place.
void add_curve_points(ValueTable& table, QTreeWidgetItem* curve_row, const wq::Curve& curve, int index,
                      const wq::ValueSpec* spec);

// `table` with a graph under it: the curve of the chosen row with the other
// curves of its group, the chosen point marked; a click on the graph chooses
// the row. `choice` keeps what is chosen for the object `object`.
QWidget* curves_block(Session& session, ValueTable* table, std::vector<CurveEntry> curves, CurveChoice& choice,
                      std::int64_t object, QWidget* parent);

}  // namespace wq::gui
