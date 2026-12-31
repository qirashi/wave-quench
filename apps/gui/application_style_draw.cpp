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
#include "style.h"
#include "style_parts.h"

#include "icons/icons.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QFontMetrics>
#include <QMainWindow>
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionMenuItem>
#include <QStyleOptionSlider>
#include <QStyleOptionViewItem>

#include <algorithm>

namespace wq::gui::style_parts {
namespace {
enum class Chevron {
    Left,
    Right,
    Down
};

void draw_chevron(QPainter* painter, const QRect& rect, Chevron direction, const QColor& color, qreal half) {
    const QPointF center = QRectF(rect).center();
    QPolygonF points;
    switch (direction) {
        case Chevron::Down:
            points = {QPointF(center.x() - half, center.y() - half / 2.0),
                      QPointF(center.x(), center.y() + half / 2.0),
                      QPointF(center.x() + half, center.y() - half / 2.0)};
            break;
        case Chevron::Left:
            points = {QPointF(center.x() + half / 2.0, center.y() - half),
                      QPointF(center.x() - half / 2.0, center.y()),
                      QPointF(center.x() + half / 2.0, center.y() + half)};
            break;
        case Chevron::Right:
            points = {QPointF(center.x() - half / 2.0, center.y() - half),
                      QPointF(center.x() + half / 2.0, center.y()),
                      QPointF(center.x() - half / 2.0, center.y() + half)};
            break;
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(color, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPolyline(points);
    painter->restore();
}
}  // namespace
// A 12 px icon of resources/icons (chevrons, check boxes) in the middle of
// `rect`, in `color`.
void ApplicationStyle::draw_small_icon(QPainter* painter, const QRect& rect, const QString& name, const QColor& color) {
    QRect box(0, 0, kSmallIconSize, kSmallIconSize);
    box.moveCenter(rect.center());
    icons::get(name, color).paint(painter, box);
}

// In the color of the text, not the palette of the option: the style sheet
// changes it in a menu item.
void ApplicationStyle::draw_check_box(const QStyleOption* option, QPainter* painter) {
    const bool checked = option->state & State_On;
    const bool enabled = option->state & State_Enabled;
    const QColor color =
        QApplication::palette().color(enabled ? QPalette::Active : QPalette::Disabled, QPalette::WindowText);
    draw_small_icon(painter, option->rect, checked ? QStringLiteral("checked") : QStringLiteral("unchecked"), color);
}

void ApplicationStyle::draw_radio_button(const QStyleOption* option, QPainter* painter) {
    const FieldColors colors = field_colors();
    const bool enabled = option->state & State_Enabled;
    const bool selected = option->state & State_On;
    const QColor color = !enabled ? option->palette.color(QPalette::Disabled, QPalette::Text)
                         : selected || (option->state & State_MouseOver) ? theme().accent
                                                                         : colors::muted();
    const QPointF center = QRectF(option->rect).center();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setBrush(enabled ? colors.fill : colors.disabled_fill);
    painter->setPen(QPen(color, 1.3));
    painter->drawEllipse(center, 6.0, 6.0);
    if (selected) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(color);
        painter->drawEllipse(center, 3.3, 3.3);
    }
    painter->restore();
}

// A chevron for an item with children of a tree, right when closed and down
// when open; no lines between the items.
void ApplicationStyle::draw_branch(const QStyleOption* option, QPainter* painter) {
    if (!(option->state & State_Children)) {
        return;
    }
    QColor color = option->palette.color(QPalette::WindowText);
    color.setAlpha(option->state & State_Enabled ? 200 : 70);
    const bool open = option->state & State_Open;
    draw_chevron(painter, option->rect, open ? Chevron::Down : Chevron::Right, color, 3.0);
}

// A menu whose items are styled draws them itself and asks the style for
// a bare check mark of a checked item only, which loses the check box the
// style draws everywhere else. This answers with the very same check box
// (or radio button); the empty box of an unchecked item is drawn by the
// style sheet (see menu_indicator_style).
void ApplicationStyle::draw_menu_check_mark(const QStyleOptionMenuItem* menu_item, QPainter* painter,
                                            const QWidget* widget) const {
    Q_UNUSED(widget);
    QStyleOptionButton indicator;
    indicator.QStyleOption::operator=(*menu_item);
    // The item keeps its check state in a field of its own, and the states
    // of the item itself must not reach the indicator drawn inside it.
    indicator.state.setFlag(State_On, menu_item->checked);
    indicator.state.setFlag(State_Off, !menu_item->checked);
    indicator.state &= ~(State_Selected | State_MouseOver | State_Sunken | State_HasFocus);
    if (menu_item->checkType == QStyleOptionMenuItem::Exclusive) {
        draw_radio_button(&indicator, painter);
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

// A borderless rounded block for tool buttons; checked buttons are tinted with the accent.
void ApplicationStyle::draw_tool_button(const QStyleOption* option, QPainter* painter) {
    const bool enabled = option->state & State_Enabled;
    const bool hovered = enabled && (option->state & State_MouseOver);
    const bool pressed = enabled && (option->state & State_Sunken);
    const bool checked = option->state & State_On;
    const bool flat = option->state & State_AutoRaise;
    if (flat && !hovered && !pressed && !checked) {
        return;
    }
    const FieldColors colors = field_colors();
    QColor fill = !enabled  ? colors.disabled_fill
                  : pressed ? colors.pressed_fill
                  : hovered ? colors.hovered_fill
                            : colors.fill;
    if (checked && enabled) {
        const int alpha = pressed ? 102 : hovered ? 82 : 64;
        fill = mix(fill, theme().accent, alpha);
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(fill);
    painter->drawRoundedRect(QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    painter->restore();
}

// A chevron matching the combo box arrow, for tool buttons with a menu.
void ApplicationStyle::draw_tool_button_arrow_down(const QStyleOption* option, QPainter* painter) {
    QColor color = option->palette.color(QPalette::ButtonText);
    color.setAlpha(option->state & State_Enabled ? 200 : 70);
    draw_chevron(painter, option->rect, Chevron::Down, color, 3.0);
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
    painter->restore();

    if (option->subControls & SC_ComboBoxArrow) {
        QColor color = option->palette.color(QPalette::ButtonText);
        if (!enabled) {
            color.setAlpha(90);
        }
        draw_chevron(painter, proxy()->subControlRect(CC_ComboBox, option, SC_ComboBoxArrow, widget), Chevron::Down,
                     color, 3.5);
    }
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

// Drawn directly without delegating to QFusionStyle::drawControl(CE_MenuItem),
// which reserves a wide checkmark/shortcut gutter (~35px) and clips short
// combo items.
void ApplicationStyle::draw_combo_item(const QStyleOptionMenuItem* menu_item, QPainter* painter,
                                       const QWidget* widget) {
    const bool enabled = menu_item->state & State_Enabled;
    const bool selected = enabled && (menu_item->state & State_Selected);

    if (selected) {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(menu_item->palette.highlight());
        painter->drawRoundedRect(QRectF(menu_item->rect).adjusted(kComboItemInset, 0, -kComboItemInset, 0),
                                 kFieldRadius, kFieldRadius);
        painter->restore();
    }

    const auto* combo_box = static_cast<const QComboBox*>(widget);
    QRect content = menu_item->rect.adjusted(kComboItemInset + kComboItemTextPadding, 0,
                                             -(kComboItemInset + kComboItemTextPadding), 0);

    if (has_icons(combo_box)) {
        const QSize icon_size = combo_box->iconSize();
        if (!menu_item->icon.isNull()) {
            const QRect icon_rect(content.left(), content.top() + (content.height() - icon_size.height()) / 2,
                                  icon_size.width(), icon_size.height());
            const QIcon::Mode mode = !enabled ? QIcon::Disabled : selected ? QIcon::Active : QIcon::Normal;
            menu_item->icon.paint(painter, icon_rect, Qt::AlignCenter, mode, QIcon::Off);
        }
        content.setLeft(content.left() + icon_size.width() + kComboItemIconGap);
    }

    if (content.width() > 0 && !menu_item->text.isEmpty()) {
        const QPalette::ColorGroup group = !enabled ? QPalette::Disabled : QPalette::Active;
        const QColor text_color = menu_item->palette.color(group, QPalette::Text);
        const QFontMetrics metrics(menu_item->font);
        const QString text = metrics.elidedText(menu_item->text, Qt::ElideRight, content.width());
        painter->save();
        painter->setFont(menu_item->font);
        painter->setPen(text_color);
        painter->drawText(content, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, text);
        painter->restore();
    }
}

bool ApplicationStyle::is_horizontal(QTabBar::Shape shape) {
    return shape == QTabBar::RoundedNorth || shape == QTabBar::TriangularNorth || shape == QTabBar::RoundedSouth ||
           shape == QTabBar::TriangularSouth;
}

bool ApplicationStyle::is_dock_tab_bar(const QWidget* widget) {
    return qobject_cast<const QTabBar*>(widget) != nullptr &&
           qobject_cast<const QMainWindow*>(widget->parentWidget()) != nullptr;
}

namespace {
struct DockTabGeometry {
    bool flush_left;
    bool flush_right;
    qreal fillet;
};

DockTabGeometry dock_tab_geometry(const QStyleOptionTab* tab, const QWidget* widget) {
    const bool flush_left = tab->rect.left() == 0;
    const bool flush_right = widget != nullptr && tab->rect.right() >= widget->width() - 1;
    const qreal fillet = dock_tab_fillet(tab->rect.width());
    return {flush_left, flush_right, fillet};
}
}  // namespace

// Dock widget tabs use the edge style: active tab matches CardBody (or CardHead
// when docked North) with rounded outer corners, concave seam fillets, and an
// accent strip along the outer edge.
void ApplicationStyle::draw_dock_tab(const QStyleOptionTab* tab, QPainter* painter, const QWidget* widget) {
    const bool selected = tab->state & State_Selected;
    const bool hovered = (tab->state & State_MouseOver) && (tab->state & State_Enabled);
    if (!selected && !hovered) {
        return;
    }

    const bool south = tab->shape == QTabBar::RoundedSouth || tab->shape == QTabBar::TriangularSouth;
    const auto geom = dock_tab_geometry(tab, widget);
    const qreal top_margin = south ? 0.0 : kDockTabOuterMargin;
    const qreal bottom_margin = south ? kDockTabOuterMargin : 0.0;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);

    if (selected) {
        const qreal pixel = 1.0 / (painter->device() ? painter->device()->devicePixelRatioF() : 1.0);
        const QTransform device = painter->deviceTransform();
        const auto snap = [pixel](qreal v) { return (qRound(v) - v) * pixel; };
        QRectF r(tab->rect);
        r.adjust(0.0, top_margin, 0.0, -bottom_margin);
        const QPointF tl = device.map(r.topLeft());
        const QPointF br = device.map(r.bottomRight());
        r.adjust(snap(tl.x()), snap(tl.y()), snap(br.x()), snap(br.y()));

        const qreal body_left = geom.flush_left ? r.left() : r.left() + geom.fillet;
        const qreal body_right = geom.flush_right ? r.right() : r.right() - geom.fillet;
        const qreal corner_radius =
            std::min<qreal>(kDockTabCornerRadius, std::max<qreal>(0.0, (body_right - body_left) / 2.0));

        QPainterPath shape;
        if (south) {
            if (geom.flush_left) {
                shape.moveTo(body_left, r.top());
            } else {
                shape.moveTo(r.left(), r.top());
                shape.arcTo(r.left() - geom.fillet, r.top(), 2 * geom.fillet, 2 * geom.fillet, 90, -90);
            }
            shape.arcTo(body_left, r.bottom() - 2 * corner_radius, 2 * corner_radius, 2 * corner_radius, 180, 90);
            shape.arcTo(body_right - 2 * corner_radius, r.bottom() - 2 * corner_radius, 2 * corner_radius,
                        2 * corner_radius, 270, 90);
            if (geom.flush_right) {
                shape.lineTo(body_right, r.top());
            } else {
                shape.arcTo(body_right, r.top(), 2 * geom.fillet, 2 * geom.fillet, 180, -90);
            }
        } else {
            if (geom.flush_left) {
                shape.moveTo(body_left, r.bottom());
            } else {
                shape.moveTo(r.left(), r.bottom());
                shape.arcTo(r.left() - geom.fillet, r.bottom() - 2 * geom.fillet, 2 * geom.fillet, 2 * geom.fillet, -90,
                            90);
            }
            shape.arcTo(body_left, r.top(), 2 * corner_radius, 2 * corner_radius, 180, -90);
            shape.arcTo(body_right - 2 * corner_radius, r.top(), 2 * corner_radius, 2 * corner_radius, 90, -90);
            if (geom.flush_right) {
                shape.lineTo(body_right, r.bottom());
            } else {
                shape.arcTo(body_right, r.bottom() - 2 * geom.fillet, 2 * geom.fillet, 2 * geom.fillet, 180, 90);
            }
        }
        shape.closeSubpath();

        const QColor window = QApplication::palette().color(QPalette::Window);
        const QColor fill = south ? window : card_head_color(window, theme().dark);
        painter->fillPath(shape, fill);

        const qreal stroke_corner = std::max<qreal>(0.0, corner_radius - 0.5);
        const qreal fillet_r = geom.fillet + 0.5;
        QPainterPath stroke;
        if (south) {
            if (geom.flush_left || geom.fillet <= 0.0) {
                stroke.moveTo(body_left + 0.5, r.top());
            } else {
                stroke.moveTo(r.left(), r.top() - 0.5);
                stroke.arcTo(r.left() - fillet_r, r.top() - 0.5, 2.0 * fillet_r, 2.0 * fillet_r, 90.0, -90.0);
            }
            stroke.arcTo(body_left + 0.5, r.bottom() - 0.5 - 2.0 * stroke_corner, 2.0 * stroke_corner,
                         2.0 * stroke_corner, 180.0, 90.0);
            stroke.arcTo(body_right - 0.5 - 2.0 * stroke_corner, r.bottom() - 0.5 - 2.0 * stroke_corner,
                         2.0 * stroke_corner, 2.0 * stroke_corner, 270.0, 90.0);
            if (geom.flush_right || geom.fillet <= 0.0) {
                stroke.lineTo(body_right - 0.5, r.top());
            } else {
                stroke.arcTo(body_right - 0.5, r.top() - 0.5, 2.0 * fillet_r, 2.0 * fillet_r, 180.0, -90.0);
            }
        } else {
            if (geom.flush_left || geom.fillet <= 0.0) {
                stroke.moveTo(body_left + 0.5, r.bottom());
            } else {
                stroke.moveTo(r.left(), r.bottom() + 0.5);
                stroke.arcTo(r.left() - fillet_r, r.bottom() + 0.5 - 2.0 * fillet_r, 2.0 * fillet_r, 2.0 * fillet_r,
                             -90.0, 90.0);
            }
            stroke.arcTo(body_left + 0.5, r.top() + 0.5, 2.0 * stroke_corner, 2.0 * stroke_corner, 180.0, -90.0);
            stroke.arcTo(body_right - 0.5 - 2.0 * stroke_corner, r.top() + 0.5, 2.0 * stroke_corner,
                         2.0 * stroke_corner, 90.0, -90.0);
            if (geom.flush_right || geom.fillet <= 0.0) {
                stroke.lineTo(body_right - 0.5, r.bottom());
            } else {
                stroke.arcTo(body_right - 0.5, r.bottom() + 0.5 - 2.0 * fillet_r, 2.0 * fillet_r, 2.0 * fillet_r, 180.0,
                             90.0);
            }
        }
        painter->setPen(QPen(block_border_color(window, theme().dark), 1.0, Qt::SolidLine, Qt::FlatCap));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(stroke);

        painter->setPen(Qt::NoPen);
        const qreal strip_height = qRound(kDockTabEdgeThickness / pixel) * pixel;
        const qreal strip_top = south ? r.bottom() - strip_height : r.top();
        painter->save();
        painter->setClipRect(QRectF(body_left, strip_top, body_right - body_left, strip_height), Qt::IntersectClip);
        painter->fillPath(shape, theme().accent);
        painter->restore();
    } else {
        const qreal left_pad = geom.flush_left ? 0.0 : geom.fillet;
        const qreal right_pad = geom.flush_right ? 0.0 : geom.fillet;
        QColor hover = theme().accent;
        hover.setAlpha(22);
        painter->setBrush(hover);
        painter->drawRoundedRect(
            QRectF(tab->rect).adjusted(left_pad + 2, top_margin + 2, -right_pad - 2, -bottom_margin - 2), 5.0, 5.0);
    }
    painter->restore();
}

void ApplicationStyle::draw_dock_tab_label(const QStyleOptionTab* tab, QPainter* painter, const QWidget* widget) {
    const bool south = tab->shape == QTabBar::RoundedSouth || tab->shape == QTabBar::TriangularSouth;
    const auto geom = dock_tab_geometry(tab, widget);
    const int left_pad = geom.flush_left ? 0 : qRound(geom.fillet);
    const int right_pad = geom.flush_right ? 0 : qRound(geom.fillet);
    const int top_pad = south ? 0 : qRound(kDockTabOuterMargin);
    const int bottom_pad = south ? qRound(kDockTabOuterMargin) : 0;
    const bool selected = tab->state & State_Selected;
    const bool hovered = tab->state & State_MouseOver;
    const bool enabled = tab->state & State_Enabled;
    const bool faded = !(selected || hovered);

    const QRect body = tab->rect.adjusted(left_pad, top_pad, -right_pad, -bottom_pad);
    const QRect content = body.adjusted(kDockTabTextPadding, 0, -kDockTabTextPadding, 0);

    QFont font = painter->font();
    if (selected) {
        font.setWeight(QFont::DemiBold);
    }
    const QFontMetrics metrics(font);
    const bool has_icon = !tab->icon.isNull();
    const QSize icon_size = tab->iconSize;
    const int icon_advance = has_icon ? icon_size.width() + kDockTabIconGap : 0;
    const int max_text_width = std::max(0, content.width() - icon_advance);
    const QString text = metrics.elidedText(tab->text, Qt::ElideRight, max_text_width);
    const int text_width = text.isEmpty() ? 0 : metrics.size(Qt::TextShowMnemonic, text).width();
    const int total_width = icon_advance + text_width;
    int x = content.left() + std::max(0, (content.width() - total_width) / 2);

    painter->save();
    if (has_icon) {
        const QRect icon_rect(x, content.top() + (content.height() - icon_size.height()) / 2, icon_size.width(),
                              icon_size.height());
        if (faded && enabled) {
            painter->setOpacity(kTabFadedAlpha / 255.0);
        }
        const QIcon::Mode mode = !enabled ? QIcon::Disabled : selected ? QIcon::Active : QIcon::Normal;
        tab->icon.paint(painter, icon_rect, Qt::AlignCenter, mode, QIcon::Off);
        painter->setOpacity(1.0);
        x += icon_advance;
    }

    if (!text.isEmpty() && max_text_width > 0) {
        QColor text_color = tab->palette.color(enabled ? QPalette::Active : QPalette::Disabled, QPalette::WindowText);
        if (faded && enabled) {
            text_color.setAlpha(kTabFadedAlpha);
        }
        painter->setFont(font);
        painter->setPen(text_color);
        painter->drawText(QRect(x, content.top(), max_text_width, content.height()),
                          Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine | Qt::TextShowMnemonic, text);
    }
    painter->restore();

    if ((tab->state & State_HasFocus) && (tab->state & State_KeyboardFocusChange)) {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(QPen(theme().accent, 1.0, Qt::DashLine));
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(QRectF(body).adjusted(4, 2, -4, -2), 4.0, 4.0);
        painter->restore();
    }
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
void ApplicationStyle::draw_tab_scroll_panel(const QStyleOption* option, QPainter* painter, const QWidget* widget) {
    const bool enabled = option->state & State_Enabled;
    const bool hovered = enabled && (option->state & State_MouseOver);
    const bool pressed = enabled && (option->state & State_Sunken);
    const QColor window = QApplication::palette().color(QPalette::Window);
    const QColor background = is_dock_tab_bar(tab_scroll_bar(widget)) ? card_ground(window, theme().dark) : window;
    const QRect& rect = option->rect;

    painter->save();
    painter->fillRect(rect, background);
    if (hovered || pressed) {
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(mix(background, option->palette.color(QPalette::WindowText),
                              pressed ? (theme().dark ? 30 : 22) : (theme().dark ? 18 : 13)));
        painter->drawRoundedRect(QRectF(rect).adjusted(2, 4, -2, -4), kFieldRadius, kFieldRadius);
    }
    painter->restore();
}

// A chevron, the way the arrow of a combo box is drawn.
void ApplicationStyle::draw_tab_scroll_arrow(const QStyleOption* option, QPainter* painter, bool left) {
    QColor text = option->palette.color(QPalette::WindowText);
    text.setAlpha(option->state & State_Enabled ? 220 : 70);
    draw_chevron(painter, option->rect, left ? Chevron::Left : Chevron::Right, text, 3.5);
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
