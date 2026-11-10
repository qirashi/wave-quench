/* Copyright (c) 2026 Qirashi
 *
 * This software is provided 'as-is', without any express or implied
 * warranty. In no event will the authors be held liable for any damages
 * arising from the use of this software.
 *
 * Permission is granted to anyone to use this software for any purpose,
 * including commercial applications, and to alter it and redistribute it
 * freely, subject to the following restrictions:
 *
 * 1. The origin of this software must not be misrepresented; you must not
 *    claim that you wrote the original software. If you use this software
 *    in a product, an acknowledgment in the product documentation would
 *    be appreciated but is not required.
 *
 * 2. Altered source versions must be plainly marked as such, and must not
 *    be misrepresented as being the original software.
 *
 * 3. This notice may not be removed or altered from any source
 *    distribution.
 */

// Altered source version: BusyBar of MainWindow.cpp in Texture Core
// (nvtt-converter), moved to a header of its own.

#pragma once

#include <QElapsedTimer>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QTimer>

#include <cmath>
#include <numbers>

namespace wq::gui
{
// Work without a known end: a stretch of the accent gliding along a thin track.
// QProgressBar's own busy mode jumps in blocks under the style sheet.
class BusyBar : public QProgressBar
{
public:
    explicit BusyBar(QWidget *parent) : QProgressBar(parent)
    {
        setRange(0, 0);
        setTextVisible(false);
        setFixedSize(96, 14);
        m_frames.setInterval(16);
        connect(&m_frames, &QTimer::timeout, this, qOverload<>(&QWidget::update));
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QProgressBar::showEvent(event);
        m_clock.start();
        m_frames.start();
    }

    void hideEvent(QHideEvent *event) override
    {
        QProgressBar::hideEvent(event);
        m_frames.stop();
    }

    void paintEvent(QPaintEvent *) override
    {
        constexpr qreal kThickness = 4.0;
        constexpr double kSweep = 1400.0; // ms from one end to the other
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF track(0.0, (height() - kThickness) / 2.0, width(), kThickness);
        QPainterPath rounded;
        rounded.addRoundedRect(track, kThickness / 2.0, kThickness / 2.0);
        QColor groove = palette().color(QPalette::WindowText);
        groove.setAlpha(40);
        painter.fillPath(rounded, groove);

        // Slow at the ends, quick in the middle.
        const double t = std::fmod(m_clock.elapsed() / kSweep, 1.0);
        const double eased = (1.0 - std::cos(t * std::numbers::pi)) / 2.0;
        const qreal length = track.width() * 0.4;
        const qreal left = track.left() - length + eased * (track.width() + length);
        QPainterPath stretch;
        stretch.addRoundedRect(QRectF(left, track.top(), length, kThickness), kThickness / 2.0, kThickness / 2.0);
        painter.fillPath(stretch.intersected(rounded), palette().color(QPalette::Accent));
    }

private:
    QTimer m_frames;
    QElapsedTimer m_clock;
};
} // namespace wq::gui
