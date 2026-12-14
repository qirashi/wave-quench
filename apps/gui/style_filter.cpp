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

#include "style_filter.h"

#include "scroll_bars.h"

#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QComboBox>
#include <QGraphicsView>
#include <QLayout>
#include <QMenu>
#include <QScrollBar>
#include <QWheelEvent>

namespace wq::gui::style_parts {
bool StyleFilter::eventFilter(QObject* object, QEvent* event) {
    switch (event->type()) {
        case QEvent::Polish:
            if (auto* bar = qobject_cast<QScrollBar*>(object)) {
                OverlayScrollBar::attach(bar);
            }
            // A style sheet radius rounds only what's painted inside the
            // rectangular window of a menu, so the window is made
            // transparent around it. On Windows that takes a frameless
            // window (or the corners come out black), and the rectangular
            // system shadow would show in the corners. Both are asked for
            // before the native window exists: a menu is polished while it
            // computes its size, before its first show.
            if (auto* menu = qobject_cast<QMenu*>(object); menu != nullptr && menu->isWindow()) {
                make_translucent(menu);
            }
            // A tool tip the same way. Its class is private to Qt, and it's
            // polished as it's made.
            if (object->inherits("QTipLabel")) {
                make_translucent(static_cast<QWidget*>(object));
            }
            // The list of a combo box is shown without being polished
            // before its native window is created, so it's made
            // translucent with the combo box, which is polished long
            // before; asking for the view creates the list window.
            if (auto* combo_box = qobject_cast<QComboBox*>(object); combo_box != nullptr && !combo_box->isEditable()) {
                auto* view = combo_box->view();
                if (QWidget* list = view->window(); list != combo_box->window()) {
                    make_translucent(list);
                    SmoothScroll::of(view->verticalScrollBar())->enable_popup_scrolling();
                    // The scroll-arrow widgets span the layout's width. Keep them inside the rounded border.
                    if (auto* layout = list->layout()) {
                        const auto margins = layout->contentsMargins();
                        layout->setContentsMargins(2, margins.top(), 2, margins.bottom());
                    }
                }
            }
            break;
        case QEvent::Enter:
        case QEvent::Leave:
            if (auto* area = qobject_cast<QAbstractScrollArea*>(object)) {
                for (QScrollBar* bar : {area->horizontalScrollBar(), area->verticalScrollBar()}) {
                    if (OverlayScrollBar* overlay = OverlayScrollBar::of(bar)) {
                        event->type() == QEvent::Enter ? overlay->flash() : overlay->hide();
                    }
                }
            }
            break;
        case QEvent::Wheel: return smooth_wheel(object, static_cast<QWheelEvent*>(event));
        default: break;
    }
    return QObject::eventFilter(object, event);
}

void StyleFilter::make_translucent(QWidget* window) {
    window->setAttribute(Qt::WA_TranslucentBackground);
    window->overrideWindowFlags(window->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
}

// Plain mouse wheel notches over a scroll area's viewport or vertical bar.
// Touchpads already scroll smoothly (pixel deltas); modified wheels (zoom,
// horizontal scrolling) keep Qt's handling.
bool StyleFilter::smooth_wheel(QObject* object, QWheelEvent* wheel) {
    if (wheel->modifiers() != Qt::NoModifier || !wheel->pixelDelta().isNull() || wheel->phase() != Qt::NoScrollPhase ||
        wheel->angleDelta().x() != 0 || wheel->angleDelta().y() == 0) {
        return false;
    }

    auto* widget = qobject_cast<QWidget*>(object);
    if (widget == nullptr) {
        return false;
    }
    QAbstractScrollArea* area = qobject_cast<QAbstractScrollArea*>(widget->parentWidget());
    if (area == nullptr || area->viewport() != widget) {
        area = scroll_area_of(widget);
        if (area == nullptr || area->verticalScrollBar() != widget) {
            return false;
        }
    }
    if (qobject_cast<QGraphicsView*>(area))
        return false;
    // Views scrolling item by item would only animate between whole rows.
    if (auto* view = qobject_cast<QAbstractItemView*>(area);
        view != nullptr && view->verticalScrollMode() != QAbstractItemView::ScrollPerPixel) {
        return false;
    }

    QScrollBar* bar = area->verticalScrollBar();
    if (!bar->isEnabled() || bar->minimum() >= bar->maximum()) {
        return false;
    }
    const int step = QApplication::wheelScrollLines() * bar->singleStep();
    SmoothScroll::of(bar)->scroll_by(-wheel->angleDelta().y() * step / 120);
    wheel->accept();
    return true;
}
}  // namespace wq::gui::style_parts
