#include "curve_graph.h"

#include "blocks.h"
#include "field_edit.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"
#include "value_table.h"

#include <QContextMenuEvent>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSplitter>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

namespace wq::gui {
namespace {

constexpr double kLeft = 56;
constexpr double kRight = 16;
constexpr double kTop = 24;
constexpr double kBottom = 34;
constexpr double kPointRadius = 4.5;
constexpr double kGrabDistance = 9;
constexpr int kSegmentSteps = 48;

// A round step for about `count` grid lines over `span`: 1, 2, 2.5 or 5 by a power of ten.
double grid_step(double span, int count) {
    const double raw = span / count;
    const double power = std::pow(10.0, std::floor(std::log10(raw)));
    for (const double factor : {1.0, 2.0, 2.5, 5.0}) {
        if (raw <= factor * power) {
            return factor * power;
        }
    }
    return 10 * power;
}

QString tick_text(double value, double step) {
    if (std::abs(value) < step * 1e-6) {
        value = 0;  // not "-1e-17"
    }
    return QString::number(value, 'g', 6);
}

QString shape_name(const wq::Choice& choice) {
    return choice.label ? tx(*choice.label) : qs(choice.name);
}

// The points of a curve, `drag` in place of its point.
std::vector<wq::CurvePoint> dragged_points(const wq::Curve& curve, int point, double x, double y) {
    auto points = curve.points;
    if (point >= 0 && point < static_cast<int>(points.size())) {
        points[point].x = x;
        points[point].y = y;
    }
    return points;
}

}  // namespace

CurveGraph::CurveGraph(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);  // Delete removes the chosen point
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    connect(&session_, &Session::game_parameter_changed, this, [this](std::int64_t id, double value) {
        if (parameter_ != 0 && id == parameter_) {
            parameter_value_ = value;
            update();
        }
    });
}

QSize CurveGraph::sizeHint() const {
    return {520, 260};
}

QSize CurveGraph::minimumSizeHint() const {
    return {240, 150};
}

void CurveGraph::set_axes(const QString& x_name, const QString& y_name, std::int64_t parameter) {
    x_name_ = x_name;
    y_name_ = y_name;
    parameter_ = parameter;
    parameter_value_ = parameter != 0 ? std::optional(session_.game_parameter(parameter)) : std::nullopt;
    parameter_drag_ = false;
    update();
}

void CurveGraph::set_curves(std::vector<GraphCurve> curves, int active) {
    curves_ = std::move(curves);
    active_ = active >= 0 && active < static_cast<int>(curves_.size()) ? active : -1;
    chosen_ = -1;
    hover_ = -1;
    drag_.reset();
    fit_view();
    update();
}

void CurveGraph::set_chosen_point(int point) {
    chosen_ = point;
    update();
}

// X over the points of every curve; Y over them and 0 when the value may
// be 0, a little wider, inside the range of the value.
void CurveGraph::fit_view() {
    bool any = false;
    Range x{0, 0};
    Range y{0, 0};
    const auto take = [&any](Range& range, double value) {
        range.min = any ? std::min(range.min, value) : value;
        range.max = any ? std::max(range.max, value) : value;
    };
    std::optional<wq::ValueRange> limits;
    for (const GraphCurve& curve : curves_) {
        if (curve.spec && curve.spec->range) {
            limits = curve.spec->range;
        }
        for (const wq::CurvePoint& point : curve.curve.points) {
            take(x, point.x);
            take(y, point.y);
            any = true;
        }
    }
    if (!any) {
        x_ = {0, 1};
        y_ = {0, 1};
        return;
    }
    if (!limits || limits->contains(0)) {
        y = {std::min(y.min, 0.0), std::max(y.max, 0.0)};
    }
    if (x.max - x.min < 1e-9) {
        x = {x.min - 1, x.max + 1};
    }
    if (y.max - y.min < 1e-9) {
        y = {y.min - 1, y.max + 1};
    }
    const double pad = (y.max - y.min) * 0.08;
    y = {y.min - pad, y.max + pad};
    if (limits) {
        y = {std::max(y.min, limits->min), std::min(y.max, limits->max)};
    }
    x_ = x;
    y_ = y;
}

QRectF CurveGraph::plot() const {
    return QRectF(rect()).adjusted(kLeft, kTop, -kRight, -kBottom);
}

QPointF CurveGraph::to_screen(double x, double y) const {
    const QRectF area = plot();
    return {area.left() + (x - x_.min) / (x_.max - x_.min) * area.width(),
            area.bottom() - (y - y_.min) / (y_.max - y_.min) * area.height()};
}

double CurveGraph::x_at(double screen) const {
    const QRectF area = plot();
    return x_.min + (screen - area.left()) / area.width() * (x_.max - x_.min);
}

double CurveGraph::y_at(double screen) const {
    const QRectF area = plot();
    return y_.min + (area.bottom() - screen) / area.height() * (y_.max - y_.min);
}

// The nearest point in reach, of the active curve first.
std::optional<CurveGraph::PointRef> CurveGraph::point_at(const QPointF& pos) const {
    std::optional<PointRef> found;
    double best = kGrabDistance;
    const auto look = [&](int curve) {
        const auto& points = curves_[curve].curve.points;
        for (int i = 0; i < static_cast<int>(points.size()); ++i) {
            const QPointF at = to_screen(points[i].x, points[i].y);
            const double distance = std::hypot(at.x() - pos.x(), at.y() - pos.y());
            if (distance <= best) {
                best = distance;
                found = PointRef{curve, i};
            }
        }
    };
    if (active_ >= 0) {
        look(active_);
        if (found) {
            return found;
        }
    }
    for (int curve = 0; curve < static_cast<int>(curves_.size()); ++curve) {
        if (curve != active_) {
            look(curve);
        }
    }
    return found;
}

bool CurveGraph::draggable(int point) const {
    if (active_ < 0 || point < 0) {
        return false;
    }
    const auto& graph = curves_[active_];
    const auto& points = graph.curve.points;
    return point < static_cast<int>(points.size()) &&
           (graph.edit || (points[point].y_field && editable(*points[point].y_field)));
}

void CurveGraph::drag_to(const QPointF& pos) {
    const auto& curve = curves_[active_];
    const auto& points = curve.curve.points;
    const int i = drag_->point;
    const bool end = i == 0 || i + 1 == static_cast<int>(points.size());
    const bool x_editable = !end && (curve.edit || (points[i].x_field && editable(*points[i].x_field)));
    if (x_editable) {
        drag_->x = std::clamp(x_at(pos.x()), points[i - 1].x, points[i + 1].x);
    }
    double y = std::clamp(y_at(pos.y()), y_.min, y_.max);
    if (curve.spec && curve.spec->range) {
        y = std::clamp(y, curve.spec->range->min, curve.spec->range->max);
    }
    drag_->y = y;
    drag_->moved = true;
    update();
}

// X as it is, Y in the curve's scale: both in one step of the history.
void CurveGraph::write_drag() {
    const auto& graph = curves_[active_];
    const auto& curve = graph.curve;
    const wq::CurvePoint& point = curve.points[drag_->point];
    if (graph.edit) {
        if (drag_->x != point.x || drag_->y != point.y) {
            if (graph.edit(static_cast<std::size_t>(drag_->point), 1,
                           wq::CurvePoint{drag_->x, drag_->y, point.shape})) {
                forget_curves();
            }
        }
        return;
    }
    std::vector<wq::Workspace::FieldSetting> settings;
    if (drag_->x != point.x && point.x_field) {
        settings.push_back({*point.x_field, drag_->x});
    }
    if (drag_->y != point.y) {
        const auto stored = wq::curve_stored(drag_->y, curve.scaling);
        if (!stored) {
            session_.log(
                wwiser::LogLevel::Warning,
                tx(Text::FieldEditDoesntFitType)
                    .arg(qs(point.y_field->name()), QString::number(drag_->y, 'g', 7), qs(point.y_field->type_name())));
        } else {
            settings.push_back({*point.y_field, *stored});
        }
    }
    if (settings.empty()) {
        return;
    }
    if (const auto error = session_.set_fields(settings)) {
        session_.log(wwiser::LogLevel::Warning, *error);
    }
}

// Between the ends of a curve of at least two points, not on the X of a point.
std::optional<CurveGraph::NewPoint> CurveGraph::new_point_at(const QPointF& pos) const {
    if (active_ < 0 || !plot().contains(pos)) {
        return std::nullopt;
    }
    const GraphCurve& graph = curves_[active_];
    const auto& points = graph.curve.points;
    if ((!graph.edit && (!graph.curve.count || !editable(*graph.curve.count))) || points.size() < 2) {
        return std::nullopt;
    }
    const double x = x_at(pos.x());
    const auto next = std::ranges::find_if(points, [x](const wq::CurvePoint& point) { return point.x > x; });
    if (x <= points.front().x || next == points.end() || x == std::prev(next)->x) {
        return std::nullopt;
    }
    double y = std::clamp(y_at(pos.y()), y_.min, y_.max);
    if (graph.spec && graph.spec->range) {
        y = std::clamp(y, graph.spec->range->min, graph.spec->range->max);
    }
    return NewPoint{static_cast<std::size_t>(next - points.begin()), x, y};
}

void CurveGraph::add_point(const NewPoint& point) {
    const auto& graph = curves_[active_];
    const wq::Curve& curve = graph.curve;
    if (graph.edit) {
        emit point_chosen(static_cast<int>(point.index));
        if (graph.edit(point.index, 0, wq::CurvePoint{point.x, point.y, curve.points[point.index - 1].shape})) {
            forget_curves();
        }
        return;
    }
    const auto stored = wq::curve_stored(point.y, curve.scaling);
    if (!stored) {
        session_.log(wwiser::LogLevel::Warning,
                     tx(Text::FieldEditDoesntFitType)
                         .arg(QStringLiteral("To"), QString::number(point.y, 'g', 7), QStringLiteral("f32")));
        return;
    }
    const wwiser::Field& count = *curve.count;
    // Chosen again on the page made anew; an error is logged.
    emit point_chosen(static_cast<int>(point.index));
    if (!session_.add_curve_point(count, point.index, point.x, *stored)) {
        forget_curves();
    }
}

// An inner point of a curve that keeps at least two: the ends hold it outside.
bool CurveGraph::removable(int point) const {
    if (active_ < 0) {
        return false;
    }
    const auto& graph = curves_[active_];
    const wq::Curve& curve = graph.curve;
    const int size = static_cast<int>(curve.points.size());
    return (graph.edit || (curve.count && editable(*curve.count))) && size > 2 && point > 0 && point + 1 < size;
}

void CurveGraph::remove_point(int point) {
    if (!removable(point)) {
        return;
    }
    const auto& graph = curves_[active_];
    emit point_chosen(point - 1);  // the one before stays chosen on the page made anew
    const auto index = static_cast<std::size_t>(point);
    const bool saved =
        graph.edit ? graph.edit(index, 1, std::nullopt) : !session_.remove_curve_point(*graph.curve.count, index);
    if (saved) {
        forget_curves();
    }
}

void CurveGraph::forget_curves() {
    curves_.clear();
    active_ = -1;
    chosen_ = -1;
    hover_ = -1;
    drag_.reset();
    update();
}

// The shapes of the segment that starts at `point`; none for the last one.
void CurveGraph::add_shapes(QMenu& menu, int point) const {
    const auto& points = curves_[active_].curve.points;
    const wq::CurvePoint& chosen = points[point];
    if ((!curves_[active_].edit && (!chosen.shape_field || !editable(*chosen.shape_field))) ||
        point + 1 >= static_cast<int>(points.size())) {
        return;
    }
    menu.addSection(tx(Text::PropsCurveShape));
    const auto current = static_cast<std::int64_t>(chosen.shape);
    for (const wq::Choice& choice : wq::curve_shape_spec().choices) {
        QAction* action = menu.addAction(shape_name(choice));
        action->setCheckable(true);
        action->setChecked(choice.value == current);
        action->setData(QVariant::fromValue(static_cast<qlonglong>(choice.value)));
    }
}

void CurveGraph::point_menu(int point, const QPoint& at) {
    QMenu menu(this);
    const QAction* edit_x = nullptr;
    const QAction* edit_y = nullptr;
    if (curves_[active_].edit) {
        if (point > 0 && point + 1 < static_cast<int>(curves_[active_].curve.points.size())) {
            edit_x = menu.addAction(tx(Text::PropsReflectEditX));
        }
        edit_y = menu.addAction(tx(Text::PropsReflectEditY));
    }
    add_shapes(menu, point);
    const QAction* remove = nullptr;
    if (removable(point)) {
        menu.addSeparator();
        remove = menu.addAction(tx(Text::PropsCurveRemovePoint));
    }
    if (menu.isEmpty()) {
        return;
    }
    const QAction* picked = menu.exec(at);
    if (!picked) {
        return;
    }
    if (picked == remove) {
        remove_point(point);
        return;
    }
    if (picked == edit_x || picked == edit_y) {
        edit_coordinate(point, picked == edit_x);
        return;
    }
    const wq::CurvePoint& chosen = curves_[active_].curve.points[point];
    if (picked->data().toLongLong() == static_cast<qlonglong>(chosen.shape)) {
        return;
    }
    if (const auto& edit = curves_[active_].edit) {
        auto changed = chosen;
        changed.shape = static_cast<wq::CurveShape>(picked->data().toLongLong());
        if (edit(static_cast<std::size_t>(point), 1, changed)) {
            forget_curves();
        }
        return;
    }
    if (const auto error = session_.set_field(*chosen.shape_field, std::int64_t{picked->data().toLongLong()})) {
        session_.log(wwiser::LogLevel::Warning, *error);
    }
}

void CurveGraph::edit_coordinate(int point, bool x) {
    if (active_ < 0 || point < 0) {
        return;
    }
    const auto& graph = curves_[active_];
    const auto& points = graph.curve.points;
    const auto index = static_cast<std::size_t>(point);
    if (index >= points.size() || (x && (index == 0 || index + 1 >= points.size()))) {
        return;
    }
    auto changed = points[index];
    double& coordinate = x ? changed.x : changed.y;
    const QString label = x ? x_name_ : y_name_;
    bool accepted = false;
    const auto text = QInputDialog::getText(this, tx(x ? Text::PropsReflectEditX : Text::PropsReflectEditY), label,
                                            QLineEdit::Normal, QString::number(coordinate, 'g', 12), &accepted);
    if (!accepted) {
        return;
    }
    const QString trimmed = text.trimmed();
    bool parsed = false;
    const double value = trimmed.toDouble(&parsed);
    if (!parsed || !std::isfinite(value)) {
        session_.log(wwiser::LogLevel::Warning,
                     tx(Text::FieldEditDoesntFitType).arg(label, text, QStringLiteral("f32")));
        return;
    }
    if (x) {
        const double min_x = points[index - 1].x;
        const double max_x = points[index + 1].x;
        if (value < min_x || value > max_x) {
            session_.log(wwiser::LogLevel::Warning,
                         tx(Text::FieldEditOutOfRange)
                             .arg(label, trimmed, QString::number(min_x, 'g', 7), QString::number(max_x, 'g', 7)));
            return;
        }
    } else if (graph.spec && graph.spec->range && !graph.spec->range->contains(value)) {
        const auto& range = *graph.spec->range;
        session_.log(wwiser::LogLevel::Warning,
                     tx(Text::FieldEditOutOfRange)
                         .arg(label, trimmed, QString::number(range.min, 'g', 7), QString::number(range.max, 'g', 7)));
        return;
    }
    if (coordinate != value) {
        coordinate = value;
        if (graph.edit(index, 1, changed)) {
            forget_curves();
        }
    }
}

// ---------------------------------------------------------------- game parameter

// The value the player plays with, held to the ends of the view as the curves are.
std::optional<double> CurveGraph::parameter_x() const {
    if (parameter_ == 0 || !parameter_value_) {
        return std::nullopt;
    }
    return std::clamp(*parameter_value_, x_.min, x_.max);
}

// On the line, or under the plot where the X axis is.
bool CurveGraph::near_parameter(const QPointF& pos) const {
    if (parameter_ == 0) {
        return false;
    }
    const QRectF area = plot();
    if (pos.x() < area.left() || pos.x() > area.right()) {
        return false;
    }
    if (pos.y() > area.bottom()) {
        return pos.y() <= rect().bottom();
    }
    const auto x = parameter_x();
    return x && pos.y() >= area.top() && std::abs(to_screen(*x, y_.min).x() - pos.x()) <= kGrabDistance / 2;
}

void CurveGraph::ask_parameter(const QPointF& pos) {
    const double value = std::clamp(x_at(pos.x()), x_.min, x_.max);
    parameter_value_ = value;
    update();
    session_.ask_game_parameter(parameter_, value);
}

// ---------------------------------------------------------------- mouse

void CurveGraph::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    const auto found = point_at(event->position());
    if (!found) {
        if (near_parameter(event->position())) {
            parameter_drag_ = true;
            setCursor(Qt::SizeHorCursor);
            ask_parameter(event->position());
        }
        return;
    }
    if (found->curve != active_) {
        active_ = found->curve;
        chosen_ = -1;
        update();
        emit curve_chosen(found->curve);
        return;
    }
    chosen_ = found->point;
    emit point_chosen(found->point);
    if (draggable(found->point)) {
        const auto& point = curves_[active_].curve.points[found->point];
        drag_ = Drag{found->point, point.x, point.y, false};
        setCursor(Qt::ClosedHandCursor);
    }
    update();
}

void CurveGraph::mouseMoveEvent(QMouseEvent* event) {
    if (drag_) {
        drag_to(event->position());
        return;
    }
    if (parameter_drag_) {
        ask_parameter(event->position());
        return;
    }
    const auto found = point_at(event->position());
    const int hover = found && found->curve == active_ ? found->point : -1;
    setCursor(draggable(hover)                    ? Qt::OpenHandCursor
              : found                             ? Qt::PointingHandCursor
              : near_parameter(event->position()) ? Qt::SizeHorCursor
                                                  : Qt::ArrowCursor);
    if (hover != hover_) {
        hover_ = hover;
        update();
    }
}

void CurveGraph::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && parameter_drag_) {
        parameter_drag_ = false;
        return;
    }
    if (event->button() != Qt::LeftButton || !drag_) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    setCursor(Qt::OpenHandCursor);
    const bool moved = drag_->moved;
    if (moved) {
        write_drag();  // the page is made anew with the new values
    }
    drag_.reset();
    update();
}

void CurveGraph::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || point_at(event->position())) {
        QWidget::mouseDoubleClickEvent(event);  // a press on the point
        return;
    }
    if (const auto point = new_point_at(event->position())) {
        add_point(*point);
    }
}

void CurveGraph::keyPressEvent(QKeyEvent* event) {
    if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) && removable(chosen_)) {
        remove_point(chosen_);
        return;
    }
    QWidget::keyPressEvent(event);
}

void CurveGraph::contextMenuEvent(QContextMenuEvent* event) {
    const auto found = point_at(event->pos());
    if (found && found->curve == active_) {
        chosen_ = found->point;
        emit point_chosen(found->point);
        update();
        point_menu(found->point, event->globalPos());
        return;
    }
    if (const auto point = new_point_at(event->pos())) {
        QMenu menu(this);
        const QAction* add = menu.addAction(tx(Text::PropsCurveAddPoint));
        if (menu.exec(event->globalPos()) == add) {
            add_point(*point);
        }
    }
}

void CurveGraph::leaveEvent(QEvent* event) {
    hover_ = -1;
    update();
    QWidget::leaveEvent(event);
}

// ---------------------------------------------------------------- drawing

QColor CurveGraph::curve_color(int curve) const {
    if (curve == active_ || curves_.size() == 1) {
        return palette().color(QPalette::Accent);
    }
    QColor color = QColor::fromHsv((curve * 67 + 30) % 360, 120, 200);
    color.setAlpha(170);
    return color;
}

void CurveGraph::draw_grid(QPainter& painter) const {
    const QRectF area = plot();
    painter.fillRect(area, palette().color(QPalette::Base));
    QColor line = colors::muted();
    line.setAlpha(60);
    const QFontMetricsF metrics(font());
    const auto lines = [&](const Range& range, int count, bool vertical) {
        const double step = grid_step(range.max - range.min, count);
        for (double value = std::ceil(range.min / step) * step; value <= range.max + step * 1e-9; value += step) {
            const QPointF at = vertical ? to_screen(value, y_.min) : to_screen(x_.min, value);
            painter.setPen(QPen(line, 1));
            if (vertical) {
                painter.drawLine(QPointF(at.x(), area.top()), QPointF(at.x(), area.bottom()));
            } else {
                painter.drawLine(QPointF(area.left(), at.y()), QPointF(area.right(), at.y()));
            }
            painter.setPen(colors::muted());
            const QString text = tick_text(value, step);
            if (vertical) {
                painter.drawText(QRectF(at.x() - 40, area.bottom() + 2, 80, metrics.height()), Qt::AlignHCenter, text);
            } else {
                painter.drawText(QRectF(0, at.y() - metrics.height() / 2, kLeft - 6, metrics.height()),
                                 Qt::AlignRight | Qt::AlignVCenter, text);
            }
        }
    };
    lines(x_, std::max(2, static_cast<int>(area.width() / 90)), true);
    lines(y_, std::max(2, static_cast<int>(area.height() / 32)), false);
    painter.setPen(QPen(line, 1));
    painter.drawRect(area);
    painter.setPen(colors::muted());
    painter.drawText(QRectF(area.left(), area.bottom() + metrics.height() + 2, area.width(), metrics.height()),
                     Qt::AlignRight, x_name_);
    painter.drawText(QRectF(4, area.top() - metrics.height() - 4, area.width(), metrics.height()), Qt::AlignLeft,
                     y_name_);
}

// Draw the segment shapes in the property units shown on the Y axis.
void CurveGraph::draw_curve(QPainter& painter, int curve) const {
    const GraphCurve& graph = curves_[curve];
    const auto points =
        curve == active_ && drag_ ? dragged_points(graph.curve, drag_->point, drag_->x, drag_->y) : graph.curve.points;
    if (points.empty()) {
        return;
    }
    QPainterPath path(to_screen(x_.min, points.front().y));
    path.lineTo(to_screen(points.front().x, points.front().y));
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        const auto& from = points[i];
        const auto& to = points[i + 1];
        if (from.shape == wq::CurveShape::Constant) {
            path.lineTo(to_screen(to.x, from.y));
        } else if (from.shape != wq::CurveShape::Linear) {
            for (int step = 1; step < kSegmentSteps; ++step) {
                const double t = static_cast<double>(step) / kSegmentSteps;
                const double y = wq::curve_segment_value(from, to, t, wq::CurveScaling::None, graph.curve.bank_version);
                path.lineTo(to_screen(std::lerp(from.x, to.x, t), y));
            }
        }
        path.lineTo(to_screen(to.x, to.y));
    }
    path.lineTo(to_screen(x_.max, points.back().y));
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(curve_color(curve), curve == active_ ? 2.0 : 1.5));
    painter.drawPath(path);
}

// The active curve's points on top.
void CurveGraph::draw_points(QPainter& painter) const {
    std::vector<int> order;
    for (int curve = 0; curve < static_cast<int>(curves_.size()); ++curve) {
        if (curve != active_) {
            order.push_back(curve);
        }
    }
    if (active_ >= 0) {
        order.push_back(active_);
    }
    for (const int curve : order) {
        const auto& graph = curves_[curve];
        const auto points = curve == active_ && drag_ ? dragged_points(graph.curve, drag_->point, drag_->x, drag_->y)
                                                      : graph.curve.points;
        const QColor color = curve_color(curve);
        for (int i = 0; i < static_cast<int>(points.size()); ++i) {
            const QPointF at = to_screen(points[i].x, points[i].y);
            const bool active = curve == active_;
            const bool marked = active && (i == chosen_ || i == hover_);
            painter.setPen(QPen(color, 1.5));
            painter.setBrush(active ? color : palette().color(QPalette::Base));
            const double radius = marked ? kPointRadius + 1.5 : active ? kPointRadius : kPointRadius - 1;
            painter.drawEllipse(at, radius, radius);
            if (active && i == chosen_) {
                painter.setBrush(Qt::NoBrush);
                painter.drawEllipse(at, radius + 3, radius + 3);
            }
        }
    }
}

// The names of the curves when there are several, the active one bold.
void CurveGraph::draw_legend(QPainter& painter) const {
    if (curves_.size() < 2) {
        return;
    }
    const QRectF area = plot();
    const QFontMetricsF metrics(font());
    double y = area.top() + 4;
    for (int curve = 0; curve < static_cast<int>(curves_.size()); ++curve) {
        QFont font = this->font();
        font.setBold(curve == active_);
        painter.setFont(font);
        const QString& name = curves_[curve].name;
        const double width = QFontMetricsF(font).horizontalAdvance(name);
        const double x = area.right() - width - 8;
        painter.setPen(QPen(curve_color(curve), 3));
        painter.drawLine(QPointF(x - 18, y + metrics.height() / 2), QPointF(x - 4, y + metrics.height() / 2));
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(QPointF(x, y + metrics.ascent()), name);
        y += metrics.height() + 2;
    }
    painter.setFont(font());
}

// X and Y of the point dragged or under the mouse.
void CurveGraph::draw_value(QPainter& painter) const {
    const int i = drag_ ? drag_->point : hover_;
    if (active_ < 0 || i < 0) {
        return;
    }
    const auto& graph = curves_[active_];
    const auto& point = graph.curve.points.at(i);
    const double x = drag_ ? drag_->x : point.x;
    const double y = drag_ ? drag_->y : point.y;
    const QString text = QStringLiteral("%1 ; %2").arg(QString::number(x, 'g', 6), number_text(y, graph.spec));
    const QFontMetricsF metrics(font());
    const QPointF at = to_screen(x, y);
    QRectF box(at.x() + 10, at.y() - metrics.height() - 10, metrics.horizontalAdvance(text) + 10, metrics.height() + 4);
    box.moveRight(std::min(box.right(), plot().right()));
    box.moveTop(std::max(box.top(), plot().top()));
    painter.setPen(Qt::NoPen);
    QColor back = palette().color(QPalette::Window);
    back.setAlpha(220);
    painter.setBrush(back);
    painter.drawRoundedRect(box, 3, 3);
    painter.setPen(palette().color(QPalette::Text));
    painter.drawText(box, Qt::AlignCenter, text);
}

// A dashed line at the value, its dot on the active curve, and the value
// with the Y there over the plot.
void CurveGraph::draw_parameter(QPainter& painter) const {
    const auto x = parameter_x();
    if (!x) {
        return;
    }
    const QRectF area = plot();
    const double screen = to_screen(*x, y_.min).x();
    QColor color = palette().color(QPalette::Text);
    color.setAlpha(parameter_drag_ ? 220 : 150);
    painter.setPen(QPen(color, 1.2, Qt::DashLine));
    painter.drawLine(QPointF(screen, area.top()), QPointF(screen, area.bottom()));
    QString text = QString::number(*parameter_value_, 'g', 5);
    if (active_ >= 0 && !curves_[active_].curve.points.empty()) {
        const GraphCurve& graph = curves_[active_];
        const wq::Curve* plotted = &graph.curve;
        wq::Curve preview;
        if (drag_) {
            preview.points = dragged_points(graph.curve, drag_->point, drag_->x, drag_->y);
            preview.bank_version = graph.curve.bank_version;
            plotted = &preview;
        }
        const double y = wq::curve_value(*plotted, *x);
        painter.setPen(QPen(curve_color(active_), 1.5));
        painter.setBrush(palette().color(QPalette::Base));
        painter.drawEllipse(to_screen(*x, y), kPointRadius - 1, kPointRadius - 1);
        text += QStringLiteral(" → ") + number_text(y, graph.spec);
    }
    const QFontMetricsF metrics(font());
    QRectF box(screen + 6, area.top() + 2, metrics.horizontalAdvance(text) + 10, metrics.height() + 4);
    if (box.right() > area.right()) {
        box.moveRight(screen - 6);
    }
    painter.setPen(Qt::NoPen);
    QColor back = palette().color(QPalette::Window);
    back.setAlpha(220);
    painter.setBrush(back);
    painter.drawRoundedRect(box, 3, 3);
    painter.setPen(palette().color(QPalette::Text));
    painter.drawText(box, Qt::AlignCenter, text);
}

void CurveGraph::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    draw_grid(painter);
    const bool empty = std::ranges::all_of(curves_, [](const GraphCurve& curve) { return curve.curve.points.empty(); });
    if (empty) {
        painter.setPen(colors::muted());
        painter.drawText(plot(), Qt::AlignCenter, tx(Text::PropsCurveNoPoints));
        return;
    }
    painter.save();
    painter.setClipRect(plot().adjusted(-kPointRadius * 3, -kPointRadius * 3, kPointRadius * 3, kPointRadius * 3));
    for (int curve = 0; curve < static_cast<int>(curves_.size()); ++curve) {
        if (curve != active_) {
            draw_curve(painter, curve);
        }
    }
    if (active_ >= 0) {
        draw_curve(painter, active_);
    }
    draw_points(painter);  // over the lines
    painter.restore();
    draw_parameter(painter);
    draw_legend(painter);
    draw_value(painter);
}

// ---------------------------------------------------------------- curves of a table

namespace {

constexpr int kCurveRole = Qt::UserRole + 30;  // the curve of a row, plus 1; 0: none
constexpr int kPointRole = Qt::UserRole + 31;  // its point, plus 1; 0: the curve's own row

// X of a point stays between its neighbours: the points go up by X.
wq::ValueSpec point_x_spec(const std::vector<wq::CurvePoint>& points, std::size_t i) {
    constexpr double kNone = std::numeric_limits<double>::infinity();
    return {wq::Editor::Number,
            wq::ValueRange{i > 0 ? points[i - 1].x : -kNone, i + 1 < points.size() ? points[i + 1].x : kNone}};
}

// Keeps the table and the graph choosing the same curve and point.
class CurveLink final : public QObject {
public:
    CurveLink(ValueTable* table, CurveGraph* graph, std::vector<CurveEntry> curves, CurveChoice& choice,
              std::int64_t object)
        : QObject(graph), table_(table), graph_(graph), curves_(std::move(curves)), choice_(choice) {
        connect(table_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* row) { choose_row(row); });
        connect(graph_, &CurveGraph::curve_chosen, this,
                [this](int shown) { select_row(members_.at(static_cast<std::size_t>(shown)), -1); });
        connect(graph_, &CurveGraph::point_chosen, this, [this](int point) { select_row(shown_, point); });
        if (choice_.object != object || choice_.curve >= static_cast<int>(curves_.size())) {
            choice_ = {object, 0, -1};
        }
        const CurveChoice start = choice_;
        show(start.curve, start.point);
        select_row(start.curve, start.point);
    }

private:
    void choose_row(const QTreeWidgetItem* row) {
        const int curve = row ? row->data(0, kCurveRole).toInt() - 1 : -1;
        if (curve >= 0) {
            show(curve, row->data(0, kPointRole).toInt() - 1);
        }
    }

    // The curve with the others of its group, the point chosen.
    void show(int curve, int point) {
        if (curve != shown_) {
            const CurveEntry& entry = curves_.at(static_cast<std::size_t>(curve));
            members_.clear();
            std::vector<GraphCurve> group;
            int active = 0;
            for (int i = 0; i < static_cast<int>(curves_.size()); ++i) {
                if (curves_[i].group == entry.group) {
                    if (i == curve) {
                        active = static_cast<int>(group.size());
                    }
                    members_.push_back(i);
                    group.push_back(curves_[i].graph);
                }
            }
            graph_->set_axes(entry.x_name, entry.y_name, entry.parameter);
            graph_->set_curves(std::move(group), active);
            shown_ = curve;
        }
        graph_->set_chosen_point(point);
        choice_.curve = curve;
        choice_.point = point;
    }

    void select_row(int curve, int point) {
        for (QTreeWidgetItemIterator it(table_); *it; ++it) {
            if ((*it)->data(0, kCurveRole).toInt() - 1 == curve && (*it)->data(0, kPointRole).toInt() - 1 == point) {
                table_->setCurrentItem(*it);
                table_->scrollToItem(*it);
                return;
            }
        }
    }

    ValueTable* table_;
    CurveGraph* graph_;
    std::vector<CurveEntry> curves_;
    CurveChoice& choice_;
    std::vector<int> members_;  // the curves of the group shown, as the graph has them
    int shown_ = -1;
};

}  // namespace

void mark_curve_row(QTreeWidgetItem* row, int index) {
    row->setData(0, kCurveRole, index + 1);
}

void add_curve_points(ValueTable& table, QTreeWidgetItem* curve_row, const wq::Curve& curve, int index,
                      const wq::ValueSpec* spec) {
    const auto& points = curve.points;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const wq::CurvePoint& point = points[i];
        auto* row = table.add_row(curve_row, number_text(point.x));
        row->setData(0, kCurveRole, index + 1);
        row->setData(0, kPointRole, static_cast<int>(i) + 1);
        if (point.x_field) {
            table.set_field(row, 0, *point.x_field, table.keep_spec(point_x_spec(points, i)));
        }
        row->setText(0, QStringLiteral("x = %1").arg(row->text(0)));
        if (point.shape_field) {
            table.set_field(row, 1, *point.shape_field, &wq::curve_shape_spec());
        } else if (const auto* shape = wq::curve_shape_spec().choice(static_cast<std::int64_t>(point.shape))) {
            table.set_text(row, 1, shape_name(*shape));
        }
        if (point.y_field) {
            table.set_curve_y(row, 2, *point.y_field, curve.scaling, spec);
        } else {
            table.set_text(row, 2, number_text(point.y, spec));
        }
    }
}

QWidget* curves_block(Session& session, ValueTable* table, std::vector<CurveEntry> curves, CurveChoice& choice,
                      std::int64_t object, QWidget* parent) {
    auto* splitter = new QSplitter(Qt::Vertical, parent);
    splitter->setHandleWidth(8);
    splitter->setChildrenCollapsible(false);
    splitter->addWidget(list_block(table, splitter));

    auto* panel = new QWidget(splitter);
    auto* graph = new CurveGraph(session, panel);
    auto* hint = localized(new QLabel(panel),
                           curves.front().graph.edit ? Text::PropsReflectCurveHint : Text::PropsCurveHint);
    hint->setObjectName(QStringLiteral("muted"));
    hint->setWordWrap(true);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(8, 8, 8, 6);
    layout->setSpacing(4);
    layout->addWidget(graph, 1);
    layout->addWidget(hint);
    splitter->addWidget(text_block(panel, splitter));
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({300, 300});
    remember_splitter(splitter, QStringLiteral("curves"));

    new CurveLink(table, graph, std::move(curves), choice, object);
    return splitter;
}

}  // namespace wq::gui
