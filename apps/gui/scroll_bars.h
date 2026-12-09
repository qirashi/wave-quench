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

// Altered source version: the overlay scroll bars and smooth wheel scrolling
// of Style.cpp of Texture Core (nvtt-converter), split out of style.cpp.

#pragma once

#include <QObject>
#include <QScrollBar>
#include <QTimer>
#include <QVariantAnimation>

class QAbstractScrollArea;
class QWidget;

namespace wq::gui::style_parts {
// The bar takes a strip this wide over the contents and is drawn inset from all its edges.
constexpr int kOverlayExtent = 10;
constexpr int kOverlayInset = 3;
constexpr int kOverlayMinLength = 20;

// The vertical/horizontal bar of a scroll area (which keeps them in containers
// of its own). Scroll bars elsewhere keep their regular look.
QAbstractScrollArea* scroll_area_of(const QWidget* bar);
bool is_overlay_scroll_bar(const QWidget* widget);

// Fade state of an overlay scroll bar: it shows up while its area is scrolled
// or entered by the cursor and fades away a second later, unless the cursor
// stays on it or drags it.
class OverlayScrollBar : public QObject {
public:
    static void attach(QScrollBar* bar);
    static OverlayScrollBar* of(const QWidget* widget);
    void flash();
    void hide();

    qreal opacity() const { return opacity_.currentValue().toReal(); }
    qreal hover() const { return hover_.currentValue().toReal(); }

protected:
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    explicit OverlayScrollBar(QScrollBar* bar);

    bool is_held() const { return bar_->underMouse() || bar_->isSliderDown(); }

    QScrollBar* bar_;
    QTimer hide_timer_;
    QVariantAnimation opacity_;
    QVariantAnimation hover_;
};

// Eases a scroll bar towards a target value. Steps arriving during the animation extend the target.
class SmoothScroll : public QObject {
public:
    static SmoothScroll* of(QScrollBar* bar);
    void scroll_by(int pixels);
    void enable_popup_scrolling();

private:
    explicit SmoothScroll(QScrollBar* bar);
    void animate_by(int pixels, int duration, QEasingCurve::Type easing);
    void popup_step(int action);

    QScrollBar* bar_;
    QVariantAnimation animation_;
    int target_ = 0;
    bool animating_ = false;
    bool popup_ = false;
};
}  // namespace wq::gui::style_parts
