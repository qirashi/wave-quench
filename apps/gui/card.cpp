#include "card.h"

#include "style_parts.h"

#include <QApplication>
#include <QDockWidget>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QPainter>
#include <QPainterPath>
#include <QTabBar>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace wq::gui {
namespace {

constexpr qreal kCardRadius = 8.0;
constexpr int kCardHeadHeight = 24;

class CardHead final : public QFrame {
public:
    using QFrame::QFrame;

    QSize sizeHint() const override {
        const QSize base = QFrame::sizeHint();
        return {base.width(), std::max(kCardHeadHeight, base.height())};
    }
};

class CardBody final : public QFrame {
public:
    using QFrame::QFrame;

protected:
    void paintEvent(QPaintEvent*) override {
        // Use the application palette instead of this widget's inherited MainWindow ground color.
        const QColor fill = QApplication::palette().color(QPalette::Window);
        const bool dark = style_parts::theme().dark;
        const QColor border = style_parts::block_border_color(fill, dark);

        const auto seam = active_tab_seam();
        const qreal w = static_cast<qreal>(width());
        const qreal h = static_cast<qreal>(height());
        const qreal r_left = (seam && seam->first <= 1) ? 0.0 : kCardRadius;
        const qreal r_right = (seam && seam->second >= width() - 2) ? 0.0 : kCardRadius;

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);

        // Filled body with square top corners and rounded bottom corners unless joined to a dock tab.
        QPainterPath body;
        body.moveTo(0.0, 0.0);
        body.lineTo(w, 0.0);
        if (r_right > 0.0) {
            body.lineTo(w, h - r_right);
            body.arcTo(w - 2.0 * r_right, h - 2.0 * r_right, 2.0 * r_right, 2.0 * r_right, 0.0, -90.0);
        } else {
            body.lineTo(w, h);
        }
        if (r_left > 0.0) {
            body.lineTo(r_left, h);
            body.arcTo(0.0, h - 2.0 * r_left, 2.0 * r_left, 2.0 * r_left, -90.0, -90.0);
        } else {
            body.lineTo(0.0, h);
        }
        body.closeSubpath();
        painter.fillPath(body, fill);

        // 1px outer border along left, bottom (continuing into the active tab seam fillets) and right edges.
        const qreal l = 0.5;
        const qreal r = w - 0.5;
        const qreal b = h - 0.5;
        QPainterPath outline;
        outline.moveTo(l, 0.0);
        if (r_left > 0.0) {
            outline.lineTo(l, b - r_left);
            outline.arcTo(l, b - 2.0 * r_left, 2.0 * r_left, 2.0 * r_left, 180.0, 90.0);
        } else {
            outline.lineTo(l, h);
        }
        const qreal bottom_start = l + r_left;
        const qreal bottom_end = r - r_right;
        if (seam) {
            const qreal fillet = style_parts::dock_tab_fillet(seam->second - seam->first);
            const qreal fillet_r = fillet + 0.5;
            const qreal seam_left = std::clamp(static_cast<qreal>(seam->first), bottom_start, bottom_end);
            const qreal seam_right = std::clamp(static_cast<qreal>(seam->second), bottom_start, bottom_end);
            if (r_left > 0.0) {
                if (seam_left > bottom_start) {
                    outline.lineTo(seam_left, b);
                }
                if (fillet > 0.0) {
                    outline.arcTo(seam_left - fillet_r, b, 2.0 * fillet_r, 2.0 * fillet_r, 90.0, -90.0);
                }
            }
            if (r_right > 0.0) {
                if (fillet > 0.0) {
                    outline.moveTo(seam_right - fillet_r, b + fillet_r);
                    outline.arcTo(seam_right - fillet_r, b, 2.0 * fillet_r, 2.0 * fillet_r, 180.0, -90.0);
                } else {
                    outline.moveTo(seam_right, b);
                }
                if (bottom_end > seam_right) {
                    outline.lineTo(bottom_end, b);
                }
                outline.arcTo(r - 2.0 * r_right, b - 2.0 * r_right, 2.0 * r_right, 2.0 * r_right, 270.0, 90.0);
                outline.lineTo(r, 0.0);
            } else {
                outline.moveTo(r, h);
                outline.lineTo(r, 0.0);
            }
        } else {
            if (bottom_end > bottom_start) {
                outline.lineTo(bottom_end, b);
            }
            if (r_right > 0.0) {
                outline.arcTo(r - 2.0 * r_right, b - 2.0 * r_right, 2.0 * r_right, 2.0 * r_right, 270.0, 90.0);
            } else {
                outline.lineTo(r, b);
            }
            outline.lineTo(r, 0.0);
        }
        painter.setPen(QPen(border, 1.0, Qt::SolidLine, Qt::FlatCap));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(outline);
    }

private:
    std::optional<std::pair<int, int>> active_tab_seam() const {
        const auto* dock = qobject_cast<const QDockWidget*>(parentWidget());
        if (dock == nullptr || dock->isFloating()) {
            return std::nullopt;
        }
        const auto* host = qobject_cast<const QMainWindow*>(dock->parentWidget());
        if (host == nullptr || host->tabifiedDockWidgets(const_cast<QDockWidget*>(dock)).isEmpty()) {
            return std::nullopt;
        }
        const QRect dock_rect = dock->geometry();
        for (const auto* bar : host->findChildren<QTabBar*>(Qt::FindDirectChildrenOnly)) {
            if (!bar->isVisible() || bar->currentIndex() < 0) {
                continue;
            }
            const QRect bar_rect = bar->geometry();
            if (bar_rect.left() >= dock_rect.left() - 2 && bar_rect.right() <= dock_rect.right() + 2 &&
                std::abs(bar_rect.top() - (dock_rect.bottom() + 1)) <= 2) {
                const QRect tab = bar->tabRect(bar->currentIndex());
                const QPoint origin = mapFrom(host, bar->pos() + tab.topLeft());
                const int left = std::clamp(origin.x(), 0, width());
                const int right = std::clamp(origin.x() + tab.width(), 0, width());
                if (right > left) {
                    return std::pair{left, right};
                }
            }
        }
        return std::nullopt;
    }
};

}  // namespace

QLabel* card_title(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("cardTitle"));
    label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    return label;
}

QFrame* card_head(const QList<QWidget*>& widgets, QWidget* parent) {
    auto* head = new CardHead(parent);
    head->setObjectName(QStringLiteral("cardHead"));
    auto* layout = new QHBoxLayout(head);
    layout->setContentsMargins(10, 1, 3, 1);
    layout->setSpacing(6);
    bool stretched = false;
    for (QWidget* widget : widgets) {
        if (widget) {
            const bool expanding = widget->sizePolicy().horizontalPolicy() == QSizePolicy::Expanding;
            layout->addWidget(widget, expanding ? 3 : 0, Qt::AlignVCenter);
            stretched = stretched || expanding;
        } else {
            layout->addStretch(1);
            stretched = true;
        }
    }
    if (!stretched) {
        layout->addStretch();
    }
    return head;
}

QFrame* card_body(QWidget* content, QWidget* parent) {
    auto* body = new CardBody(parent);
    body->setObjectName(QStringLiteral("cardBody"));
    auto* layout = new QVBoxLayout(body);
    layout->setContentsMargins(9, 8, 9, 9);
    layout->addWidget(content);
    return body;
}

}  // namespace wq::gui
