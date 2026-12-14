#include "transport_parts.h"

#include "application.h"
#include "buttons.h"
#include "gui_text.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "audio/decoder.h"
#include "icons/icons.h"

#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QtConcurrent/QtConcurrentRun>

#include <wwiser/wem.h>
#include <algorithm>
#include <cmath>

namespace wq::gui {
namespace {

constexpr float kMeterFall = 0.80f;  // per tick
constexpr double kMeterFloorDb = -48.0;

double meter_height(float level) {
    if (level <= 0.0f) {
        return 0.0;
    }
    const double db = 20.0 * std::log10(level);
    return std::clamp((db - kMeterFloorDb) / -kMeterFloorDb, 0.0, 1.0);
}

}  // namespace

// "1:05.3": tenths matter, most sounds are short.
QString time_text(double seconds) {
    const auto tenths = static_cast<long long>(std::floor(std::max(seconds, 0.0) * 10.0));
    return QStringLiteral("%1:%2.%3").arg(tenths / 600).arg(tenths / 10 % 60, 2, 10, QLatin1Char('0')).arg(tenths % 10);
}

QFont scaled_font(const QFont& base, double scale, bool bold) {
    QFont font = base;
    font.setPointSizeF(std::max(6.5, font.pointSizeF() * scale));
    font.setBold(bold);
    return font;
}

Waveform::Waveform(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(64);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tx(Text::TransportClickToGoToThePlace));
}

void Waveform::set_peaks(std::vector<float> peaks) {
    peaks_ = std::move(peaks);
    update();
}

void Waveform::set_progress(double progress) {
    if (std::abs(progress - progress_) > 0.0005) {
        progress_ = progress;
        update();
    }
}

void Waveform::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && width() > 0) {
        emit seek(std::clamp(event->position().x() / width(), 0.0, 1.0));
    }
}

void Waveform::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath frame;
    frame.addRoundedRect(QRectF(rect()), 6, 6);
    painter.fillPath(frame, palette().color(QPalette::Base));

    const QColor played = palette().color(QPalette::Accent);
    QColor rest = colors::muted();
    rest.setAlpha(palette().color(QPalette::Window).lightnessF() < 0.5 ? 150 : 220);
    const qreal middle = height() / 2.0;
    const qreal reach = height() / 2.0 - 5;
    if (peaks_.empty()) {
        painter.setPen(QPen(rest, 1));
        painter.drawLine(QPointF(6, middle), QPointF(width() - 6, middle));
        return;
    }
    constexpr qreal kStep = 3.0;
    const int bars = std::max(1, static_cast<int>((width() - 8) / kStep));
    for (int bar = 0; bar < bars; ++bar) {
        const auto from = static_cast<std::size_t>(bar * static_cast<int>(peaks_.size()) / bars);
        const auto to =
            std::max(from + 1, static_cast<std::size_t>((bar + 1) * static_cast<int>(peaks_.size()) / bars));
        float peak = 0.0f;
        for (std::size_t i = from; i < to && i < peaks_.size(); ++i) {
            peak = std::max(peak, peaks_[i]);
        }
        const qreal half = std::max<qreal>(1.0, std::sqrt(peak) * reach);
        const qreal x = 4 + bar * kStep;
        painter.fillRect(QRectF(x, middle - half, kStep - 1, half * 2),
                         static_cast<double>(bar) / bars < progress_ ? played : rest);
    }
}

LevelMeter::LevelMeter(QWidget* parent) : QWidget(parent) {
    setFixedWidth(44);
    setToolTip(tx(Text::TransportLeftAndRightChannelLevelDB));
}

void LevelMeter::push(float left, float right) {
    const float new_left = std::max(left, left_ * kMeterFall);
    const float new_right = std::max(right, right_ * kMeterFall);
    if (new_left != left_ || new_right != right_) {
        left_ = new_left < 0.001f ? 0.0f : new_left;
        right_ = new_right < 0.001f ? 0.0f : new_right;
        update();
    }
}

void LevelMeter::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF area(20, kInset, 22, height() - 2 * kInset);
    QFont small = font();
    small.setPointSizeF(std::max(6.5, small.pointSizeF() * 0.75));
    painter.setFont(small);
    painter.setPen(colors::muted());
    for (const int db : {0, -6, -12, -24, -48}) {
        const qreal y = area.bottom() - area.height() * (db - kMeterFloorDb) / -kMeterFloorDb;
        painter.drawText(QRectF(0, y - 7, 17, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(db));
    }
    const QColor track = palette().color(QPalette::Base);
    const auto bar = [&](qreal x, float level) {
        const QRectF whole(x, area.top(), 8, area.height());
        QPainterPath shape;
        shape.addRoundedRect(whole, 3, 3);
        painter.fillPath(shape, track);
        const qreal filled = area.height() * meter_height(level);
        if (filled <= 0) {
            return;
        }
        painter.save();
        painter.setClipPath(shape);
        QLinearGradient fill(whole.bottomLeft(), whole.topLeft());
        fill.setColorAt(0.0, colors::added());
        fill.setColorAt(0.80, colors::added());
        fill.setColorAt(0.88, colors::modified());
        fill.setColorAt(1.0, colors::error());
        painter.fillRect(QRectF(x, whole.bottom() - filled, 8, filled), fill);
        painter.restore();
    };
    bar(area.left(), left_);
    bar(area.left() + 11, right_);
}

ElidedLabel::ElidedLabel(QWidget* parent) : QLabel(parent) {
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
}

void ElidedLabel::set_full_text(const QString& text) {
    full_ = text;
    setToolTip(text);
    elide();
}

void ElidedLabel::resizeEvent(QResizeEvent* event) {
    QLabel::resizeEvent(event);
    elide();
}

}  // namespace wq::gui
