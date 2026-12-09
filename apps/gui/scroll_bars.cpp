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

// Altered source version: part of Style.cpp of Texture Core (nvtt-converter).

#include "scroll_bars.h"

#include <QAbstractScrollArea>
#include <QEasingCurve>
#include <QEvent>
#include <QScrollBar>
#include <QSignalBlocker>

#include <algorithm>

namespace wq::gui::style_parts {
namespace {
const char* const kOverlayProperty = "wqOverlayScrollBar";
const char* const kSmoothProperty = "wqSmoothScroll";

constexpr int kFadeDuration = 150;
constexpr int kHideDelay = 1000;
constexpr int kSmoothDuration = 220;
constexpr int kPopupStepDuration = 100;

void animate_to(QVariantAnimation& animation, qreal target) {
    if (animation.endValue().isValid() && animation.endValue().toReal() == target) {
        return;
    }
    const qreal current = animation.currentValue().toReal();
    animation.stop();
    animation.setStartValue(current);
    animation.setEndValue(target);
    animation.start();
}
}  // namespace

QAbstractScrollArea* scroll_area_of(const QWidget* bar) {
    if (bar == nullptr || bar->parentWidget() == nullptr) {
        return nullptr;
    }
    auto* area = qobject_cast<QAbstractScrollArea*>(bar->parentWidget()->parentWidget());
    if (area == nullptr || (area->verticalScrollBar() != bar && area->horizontalScrollBar() != bar)) {
        return nullptr;
    }
    return area;
}

bool is_overlay_scroll_bar(const QWidget* widget) {
    return scroll_area_of(widget) != nullptr;
}

void OverlayScrollBar::attach(QScrollBar* bar) {
    if (is_overlay_scroll_bar(bar) && !bar->property(kOverlayProperty).isValid()) {
        new OverlayScrollBar(bar);
    }
}

OverlayScrollBar* OverlayScrollBar::of(const QWidget* widget) {
    return widget != nullptr
               ? static_cast<OverlayScrollBar*>(qvariant_cast<QObject*>(widget->property(kOverlayProperty)))
               : nullptr;
}

void OverlayScrollBar::flash() {
    animate_to(opacity_, 1.0);
    if (!is_held()) {
        hide_timer_.start();
    }
}

void OverlayScrollBar::hide() {
    if (!is_held()) {
        hide_timer_.stop();
        animate_to(opacity_, 0.0);
    }
}

// A dragged bar has the mouse grabbed, so it's left only once released.
bool OverlayScrollBar::eventFilter(QObject* object, QEvent* event) {
    if (event->type() == QEvent::Enter) {
        hide_timer_.stop();
        animate_to(opacity_, 1.0);
        animate_to(hover_, 1.0);
    } else if (event->type() == QEvent::Leave) {
        animate_to(hover_, 0.0);
        if (!bar_->isSliderDown()) {
            hide_timer_.start();
        }
    }
    return QObject::eventFilter(object, event);
}

OverlayScrollBar::OverlayScrollBar(QScrollBar* bar) : QObject(bar), bar_(bar) {
    bar_->setProperty(kOverlayProperty, QVariant::fromValue<QObject*>(this));
    bar_->installEventFilter(this);

    hide_timer_.setSingleShot(true);
    hide_timer_.setInterval(kHideDelay);
    connect(&hide_timer_, &QTimer::timeout, this, [this] { animate_to(opacity_, 0.0); });
    for (QVariantAnimation* animation : {&opacity_, &hover_}) {
        animation->setDuration(kFadeDuration);
        connect(animation, &QVariantAnimation::valueChanged, bar_, qOverload<>(&QWidget::update));
    }
    connect(bar_, &QAbstractSlider::valueChanged, this, &OverlayScrollBar::flash);
    connect(bar_, &QAbstractSlider::sliderReleased, this, [this] {
        if (!bar_->underMouse()) {
            hide_timer_.start();
        }
    });
}

SmoothScroll* SmoothScroll::of(QScrollBar* bar) {
    auto* existing = static_cast<SmoothScroll*>(qvariant_cast<QObject*>(bar->property(kSmoothProperty)));
    return existing != nullptr ? existing : new SmoothScroll(bar);
}

void SmoothScroll::scroll_by(int pixels) {
    animate_by(pixels, kSmoothDuration, popup_ ? QEasingCurve::OutQuad : QEasingCurve::OutCubic);
}

void SmoothScroll::enable_popup_scrolling() {
    popup_ = true;
    connect(bar_, &QScrollBar::actionTriggered, this, &SmoothScroll::popup_step, Qt::UniqueConnection);
}

void SmoothScroll::popup_step(int action) {
    if (action != QAbstractSlider::SliderSingleStepAdd && action != QAbstractSlider::SliderSingleStepSub) {
        return;
    }

    // The popup arrows trigger single steps. Qt emits the action before committing the new value.
    const int value = bar_->value();
    const int pixels = bar_->sliderPosition() - value;
    bar_->setSliderPosition(value);
    animate_by(pixels, kPopupStepDuration, QEasingCurve::Linear);
}

void SmoothScroll::animate_by(int pixels, int duration, QEasingCurve::Type easing) {
    const bool running = animation_.state() == QAbstractAnimation::Running;
    const int from = running ? target_ : bar_->value();
    const int target = std::clamp(from + pixels, bar_->minimum(), bar_->maximum());
    if (running && target == target_) {
        return;
    }
    target_ = target;
    animation_.stop();
    if (target_ == bar_->value()) {
        return;
    }
    {
        const QSignalBlocker blocker(&animation_);
        animation_.setDuration(duration);
        animation_.setEasingCurve(easing);
        animation_.setStartValue(static_cast<qreal>(bar_->value()));
        animation_.setEndValue(static_cast<qreal>(target_));
    }
    animation_.start();
}

SmoothScroll::SmoothScroll(QScrollBar* bar) : QObject(bar), bar_(bar) {
    bar_->setProperty(kSmoothProperty, QVariant::fromValue<QObject*>(this));
    connect(&animation_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        animating_ = true;
        bar_->setValue(qRound(value.toReal()));
        animating_ = false;
    });
    // Anything else moving the bar (dragging, keys, scrollTo...) wins.
    connect(bar_, &QAbstractSlider::valueChanged, this, [this] {
        if (!animating_) {
            animation_.stop();
        }
    });
}
}  // namespace wq::gui::style_parts
