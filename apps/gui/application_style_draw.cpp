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

#include "application_style.h"

#include "scroll_bars.h"
#include "style_parts.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QImage>
#include <QPainter>
#include <QPixmap>
#include <QPixmapCache>
#include <QStyleFactory>

#include <algorithm>

namespace wq::gui::style_parts {
// An image of resources/checkbox. They are white and would be lost in the
// light scheme, so only their shapes are taken, in the color of the text.
// Not the palette of the option: the style sheet changes it in a menu item.
void ApplicationStyle::draw_check_box(const QStyleOption* option, QPainter* painter) {
    const bool checked = option->state & State_On;
    const bool enabled = option->state & State_Enabled;
    const bool large = painter->device() != nullptr && painter->device()->devicePixelRatioF() > 1.0;
    const QColor color =
        QApplication::palette().color(enabled ? QPalette::Active : QPalette::Disabled, QPalette::WindowText);
    const QString name = QStringLiteral(":/app/checkbox/%1%2.png")
                             .arg(checked ? QStringLiteral("checked") : QStringLiteral("unchecked"),
                                  large ? QStringLiteral("@2x") : QString());
    const QString key = QStringLiteral("wq-check:%1:%2").arg(name, color.name(QColor::HexArgb));

    QPixmap pixmap;
    if (!QPixmapCache::find(key, &pixmap)) {
        QImage image = QImage(name).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QPainter tint(&image);
        tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
        tint.fillRect(image.rect(), color);
        tint.end();
        pixmap = QPixmap::fromImage(image);
        QPixmapCache::insert(key, pixmap);
    }

    QRect box(0, 0, kCheckBoxSize, kCheckBoxSize);
    box.moveCenter(option->rect.center());
    painter->save();
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawPixmap(box, pixmap);
    painter->restore();
}

// A menu whose items are styled draws them itself and asks the style for
// a bare check mark of a checked item only, which loses the check box the
// style draws everywhere else. This answers with the very same check box
// (or radio button); the empty box of an unchecked item is drawn by the
// style sheet (see menu_indicator_style).
void ApplicationStyle::draw_menu_check_mark(const QStyleOptionMenuItem* menu_item, QPainter* painter,
                                            const QWidget* widget) const {
    QStyleOptionButton indicator;
    indicator.QStyleOption::operator=(*menu_item);
    // The item keeps its check state in a field of its own, and the states
    // of the item itself must not reach the indicator drawn inside it.
    indicator.state.setFlag(State_On, menu_item->checked);
    indicator.state.setFlag(State_Off, !menu_item->checked);
    indicator.state &= ~(State_Selected | State_MouseOver | State_Sunken | State_HasFocus);
    if (menu_item->checkType == QStyleOptionMenuItem::Exclusive) {
        QProxyStyle::drawPrimitive(PE_IndicatorRadioButton, &indicator, painter, widget);
        return;
    }
    draw_check_box(&indicator, painter);
}

// A flat rounded block; the default button is outlined with the accent, a
// checked one is filled with the highlight.
void ApplicationStyle::draw_button(const QStyleOptionButton* option, QPainter* painter) const {
    const FieldColors colors = field_colors();
    const bool enabled = option->state & State_Enabled;
    const bool hovered = enabled && (option->state & State_MouseOver);
    const bool pressed = enabled && (option->state & State_Sunken);
    const bool checked = enabled && (option->state & State_On);
    if ((option->features & QStyleOptionButton::Flat) && !hovered && !pressed && !checked) {
        return;
    }

    QColor fill = !enabled  ? colors.disabled_fill
                  : pressed ? colors.pressed_fill
                  : hovered ? colors.hovered_fill
                            : colors.fill;
    QColor border = !enabled ? colors.disabled_border : hovered ? colors.hovered_border : colors.border;
    if (checked) {
        fill = option->palette.color(QPalette::Highlight);
        border = fill;
    }
    if (enabled && (option->features & QStyleOptionButton::DefaultButton)) {
        border = theme().accent;
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(border);
    painter->setBrush(fill);
    painter->drawRoundedRect(QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5), kFieldRadius, kFieldRadius);
    painter->restore();
}

// A field like a button with a chevron; Fusion puts the text over it.
void ApplicationStyle::draw_combo_box(const QStyleOptionComboBox* option, QPainter* painter,
                                      const QWidget* widget) const {
    const FieldColors colors = field_colors();
    const bool enabled = option->state & State_Enabled;
    const bool hovered = enabled && (option->state & State_MouseOver);
    const bool open = enabled && (option->state & State_On);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    if (option->frame) {
        const QColor fill = !enabled  ? colors.disabled_fill
                            : open    ? colors.pressed_fill
                            : hovered ? colors.hovered_fill
                                      : colors.fill;
        const QColor border = !enabled          ? colors.disabled_border
                              : hovered || open ? colors.hovered_border
                                                : colors.border;
        painter->setPen(border);
        painter->setBrush(fill);
        painter->drawRoundedRect(QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5), kFieldRadius, kFieldRadius);
    }

    if (option->subControls & SC_ComboBoxArrow) {
        QColor color = option->palette.color(QPalette::ButtonText);
        if (!enabled) {
            color.setAlpha(90);
        }
        const QPointF center = QRectF(proxy()->subControlRect(CC_ComboBox, option, SC_ComboBoxArrow, widget)).center();
        constexpr qreal half = 3.5;
        painter->setPen(QPen(color, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        painter->drawPolyline(
            QPolygonF({QPointF(center.x() - half, center.y() - half / 2), QPointF(center.x(), center.y() + half / 2),
                       QPointF(center.x() + half, center.y() - half / 2)}));
    }
    painter->restore();
}

bool ApplicationStyle::is_combo_item(const QStyleOptionMenuItem* menu_item, const QWidget* widget) {
    return menu_item != nullptr && menu_item->menuItemType != QStyleOptionMenuItem::Separator &&
           qobject_cast<const QComboBox*>(widget) != nullptr;
}

bool ApplicationStyle::has_icons(const QComboBox* combo_box) {
    for (int i = 0; i < combo_box->count(); ++i) {
        if (!combo_box->itemIcon(i).isNull()) {
            return true;
        }
    }
    return false;
}

// A list in a rounded block of its own (#listBlock in the style sheet).
bool ApplicationStyle::in_list_block(const QWidget* widget) {
    return qobject_cast<const QAbstractItemView*>(widget) != nullptr && widget->parentWidget() != nullptr &&
           widget->parentWidget()->objectName() == QLatin1StringView("listBlock");
}

// The selection as a rounded block inset from the sides of the list, so its
// corners don't run into the ones of the list block. The cells of a table row
// make one block: each draws its part, clipped to itself.
void ApplicationStyle::draw_list_item_panel(const QStyleOptionViewItem* item, QPainter* painter,
                                            const QWidget* widget) const {
    QStyleOptionViewItem plain(*item);
    plain.state &= ~State_Selected;
    QProxyStyle::drawPrimitive(PE_PanelItemViewItem, &plain, painter, widget);
    if (!(item->state & State_Selected)) {
        return;
    }
    const int columns = item->index.isValid() ? item->index.model()->columnCount(item->index.parent()) : 1;
    const bool first = item->index.column() == 0;
    const bool last = item->index.column() == columns - 1;
    const QRectF block =
        QRectF(item->rect)
            .adjusted(first ? kListItemInset : -2 * kFieldRadius, 1, last ? -kListItemInset : 2 * kFieldRadius, -1);
    const QPalette::ColorGroup group = !(item->state & State_Enabled) ? QPalette::Disabled
                                       : (item->state & State_Active) ? QPalette::Active
                                                                      : QPalette::Inactive;
    painter->save();
    painter->setClipRect(item->rect, Qt::IntersectClip);
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(item->palette.brush(group, QPalette::Highlight));
    painter->drawRoundedRect(block, kFieldRadius, kFieldRadius);
    painter->restore();
}

// An item of the list of a combo box, its selection a rounded block like
// the one of a menu item; the text keeps its color over it, as in a menu.
void ApplicationStyle::draw_combo_item(const QStyleOptionMenuItem* menu_item, QPainter* painter,
                                       const QWidget* widget) const {
    QStyleOptionMenuItem item(*menu_item);
    if ((item.state & State_Selected) && (item.state & State_Enabled)) {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(item.palette.highlight());
        painter->drawRoundedRect(QRectF(item.rect).adjusted(kComboItemInset, 0, -kComboItemInset, 0), kFieldRadius,
                                 kFieldRadius);
        painter->restore();
    }
    item.state &= ~State_Selected;
    item.rect.adjust(kComboItemInset + kComboItemTextIndent, 0, -kComboItemInset, 0);

    // The style puts the text after the icon only when there is one, so an
    // item without an icon among the ones with it gets a blank icon to keep
    // the text in a single column.
    const auto* combo_box = static_cast<const QComboBox*>(widget);
    if (item.icon.isNull() && has_icons(combo_box)) {
        QPixmap blank(combo_box->iconSize());
        blank.fill(Qt::transparent);
        item.icon = QIcon(blank);
    }
    QProxyStyle::drawControl(CE_MenuItem, &item, painter, widget);
}

bool ApplicationStyle::is_horizontal(QTabBar::Shape shape) {
    return shape == QTabBar::RoundedNorth || shape == QTabBar::TriangularNorth || shape == QTabBar::RoundedSouth ||
           shape == QTabBar::TriangularSouth;
}

// Each tab is an outlined pill, like a chip: the current one filled and
// outlined with the accent, the one under the cursor filled.
void ApplicationStyle::draw_tab(const QStyleOptionTab* tab, QPainter* painter) const {
    const bool selected = tab->state & State_Selected;
    const bool hovered = (tab->state & State_MouseOver) && (tab->state & State_Enabled);
    const QColor window = tab->palette.color(QPalette::Window);

    QColor fill = Qt::transparent;
    QColor outline = pill_line(window, theme().dark);
    if (selected) {
        fill = theme().accent;
        fill.setAlpha(kPillCheckedAlpha);
        outline = theme().accent;
    } else if (hovered) {
        fill = pill_hover_fill(window, theme().dark);
    }
    // Half a pixel in, so the 1px outline is sharp.
    const QRectF pill = QRectF(tab->rect).adjusted(kTabPillInsetX + 0.5, kTabPillInsetY + 0.5, -kTabPillInsetX - 0.5,
                                                   -kTabPillInsetY - 0.5);
    const qreal radius = pill.height() / 2.0;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(outline, 1.0));
    painter->setBrush(fill);
    painter->drawRoundedRect(pill, radius, radius);
    painter->restore();
}

// The tab bar of a scroll arrow (QTabBarPrivate::init names them).
const QTabBar* ApplicationStyle::tab_scroll_bar(const QWidget* widget) {
    if (widget == nullptr || (widget->objectName() != QLatin1StringView("ScrollLeftButton") &&
                              widget->objectName() != QLatin1StringView("ScrollRightButton"))) {
        return nullptr;
    }
    return qobject_cast<const QTabBar*>(widget->parentWidget());
}

// The window over the tabs scrolled under the arrow and a block under the
// cursor.
void ApplicationStyle::draw_tab_scroll_panel(const QStyleOption* option, QPainter* painter) {
    const bool enabled = option->state & State_Enabled;
    const bool hovered = enabled && (option->state & State_MouseOver);
    const bool pressed = enabled && (option->state & State_Sunken);
    const QColor window = option->palette.color(QPalette::Window);
    const QRect& rect = option->rect;

    painter->save();
    painter->fillRect(rect, window);
    if (hovered || pressed) {
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(mix(window, option->palette.color(QPalette::WindowText),
                              pressed ? (theme().dark ? 30 : 22) : (theme().dark ? 18 : 13)));
        painter->drawRoundedRect(QRectF(rect).adjusted(2, 4, -2, -4), kFieldRadius, kFieldRadius);
    }
    painter->restore();
}

// A chevron, the way the arrow of a combo box is drawn.
void ApplicationStyle::draw_tab_scroll_arrow(const QStyleOption* option, QPainter* painter, bool left) {
    QColor text = option->palette.color(QPalette::WindowText);
    text.setAlpha(option->state & State_Enabled ? 220 : 70);
    const QPointF center = QRectF(option->rect).center();
    constexpr qreal half = 3.5;
    const qreal toward = left ? -half / 2 : half / 2;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(text, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPolyline(
        QPolygonF({QPointF(center.x() - toward, center.y() - half), QPointF(center.x() + toward, center.y()),
                   QPointF(center.x() - toward, center.y() + half)}));
    painter->restore();
}

// A thin line along the side of the tab bar that faces its pages, in the
// color of the outlines of the tabs.
// Telegram's alphas, over the text color instead of black: the groove grows
// stronger while the cursor is on the strip, the bar while it's dragged.
void ApplicationStyle::draw_overlay_scroll_bar(const QStyleOptionSlider* option, QPainter* painter,
                                               const QWidget* widget) const {
    const OverlayScrollBar* overlay = OverlayScrollBar::of(widget);
    const qreal opacity = overlay != nullptr ? overlay->opacity() : 1.0;
    if (opacity <= 0.0) {
        return;
    }

    const qreal hover = overlay != nullptr ? overlay->hover() : 0.0;
    const bool slider_active = (option->activeSubControls & SC_ScrollBarSlider) != 0;
    const QMargins across = option->orientation == Qt::Horizontal ? QMargins(0, kOverlayInset, 0, kOverlayInset)
                                                                  : QMargins(kOverlayInset, 0, kOverlayInset, 0);
    const QRectF groove(
        proxy()->subControlRect(CC_ScrollBar, option, SC_ScrollBarGroove, widget).marginsRemoved(across));
    const QRectF slider(
        proxy()->subControlRect(CC_ScrollBar, option, SC_ScrollBarSlider, widget).marginsRemoved(across));
    const qreal radius = std::min(groove.width(), groove.height()) / 2.0;

    QColor groove_color = option->palette.color(QPalette::WindowText);
    QColor slider_color = groove_color;
    groove_color.setAlpha(qRound(opacity * (0x1A + (0x2C - 0x1A) * hover)));
    slider_color.setAlpha(qRound(opacity * (slider_active ? 0x7A : 0x53)));

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(groove_color);
    painter->drawRoundedRect(groove, radius, radius);
    painter->setBrush(slider_color);
    painter->drawRoundedRect(slider, radius, radius);
    painter->restore();
}
}  // namespace wq::gui::style_parts
