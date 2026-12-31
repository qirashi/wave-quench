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
#include <QPainter>
#include <QToolButton>

#include <algorithm>

namespace wq::gui::style_parts {
void ApplicationStyle::drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                                     const QWidget* widget) const {
    switch (element) {
        case PE_IndicatorMenuCheckMark:
            if (const auto* menu_item = qstyleoption_cast<const QStyleOptionMenuItem*>(option)) {
                draw_menu_check_mark(menu_item, painter, widget);
                return;
            }
            break;
        case PE_IndicatorCheckBox:
            if (!(option->state & State_NoChange)) {
                draw_check_box(option, painter);
                return;
            }
            break;
        case PE_IndicatorRadioButton:
            if (option != nullptr) {
                draw_radio_button(option, painter);
                return;
            }
            break;
        case PE_PanelButtonCommand:
            if (const auto* button = qstyleoption_cast<const QStyleOptionButton*>(option)) {
                draw_button(button, painter);
                return;
            }
            break;
        // The outline of a default button is drawn with the button.
        case PE_FrameDefaultButton: return;
        // The tabs are pills: no line under them.
        case PE_FrameTabBarBase: return;
        // The style sheet draws a tool button with an arrow through
        // QWindowsStyle, which asks for its panel and arrow here.
        case PE_PanelButtonTool:
            if (tab_scroll_bar(widget) != nullptr) {
                draw_tab_scroll_panel(option, painter, widget);
                return;
            }
            if (qobject_cast<const QToolButton*>(widget) != nullptr) {
                draw_tool_button(option, painter);
                return;
            }
            break;
        case PE_IndicatorBranch: draw_branch(option, painter); return;
        // The menu of a tool button opens below it.
        case PE_IndicatorArrowDown:
            if (qobject_cast<const QToolButton*>(widget) != nullptr) {
                draw_tool_button_arrow_down(option, painter);
                return;
            }
            break;
        case PE_IndicatorArrowLeft:
        case PE_IndicatorArrowRight:
            if (tab_scroll_bar(widget) != nullptr) {
                draw_tab_scroll_arrow(option, painter, element == PE_IndicatorArrowLeft);
                return;
            }
            break;
        // The window of the list of a combo box isn't reached by the style
        // sheet of the application at all (unstylable() in
        // qstylesheetstyle.cpp), so its rounded panel is drawn here, the way
        // the style sheet draws the one of a menu.
        case PE_PanelMenu:
            if (widget != nullptr && qobject_cast<const QComboBox*>(widget->parentWidget()) != nullptr) {
                painter->save();
                painter->setRenderHint(QPainter::Antialiasing);
                painter->setPen(theme().combo_list_border);
                painter->setBrush(theme().combo_list);
                painter->drawRoundedRect(QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5), kMenuRadius, kMenuRadius);
                painter->restore();
                return;
            }
            break;
        case PE_PanelItemViewItem:
            if (const auto* item = qstyleoption_cast<const QStyleOptionViewItem*>(option);
                item != nullptr && in_list_block(widget)) {
                draw_list_item_panel(item, painter, widget);
                return;
            }
            break;
        // A table fills the whole cell with its selection here first.
        case PE_PanelItemViewRow:
            if (const auto* item = qstyleoption_cast<const QStyleOptionViewItem*>(option);
                item != nullptr && in_list_block(widget)) {
                QStyleOptionViewItem plain(*item);
                plain.state &= ~State_Selected;
                QProxyStyle::drawPrimitive(element, &plain, painter, widget);
                return;
            }
            break;
        default: break;
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
}

void ApplicationStyle::drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                                   const QWidget* widget) const {
    const auto* tab = qstyleoption_cast<const QStyleOptionTab*>(option);
    if (element == CE_TabBarTabShape && tab != nullptr && is_horizontal(tab->shape)) {
        if (is_dock_tab_bar(widget)) {
            draw_dock_tab(tab, painter, widget);
        } else {
            draw_tab(tab, painter);
        }
        return;
    }
    if (element == CE_TabBarTabLabel && tab != nullptr && is_dock_tab_bar(widget) && is_horizontal(tab->shape)) {
        draw_dock_tab_label(tab, painter, widget);
        return;
    }
    // The names of the tabs that are neither current nor hovered are faded.
    if (element == CE_TabBarTabLabel && tab != nullptr && !(tab->state & (State_Selected | State_MouseOver))) {
        QStyleOptionTab faded(*tab);
        QColor text = faded.palette.color(QPalette::WindowText);
        text.setAlpha(kTabFadedAlpha);
        faded.palette.setColor(QPalette::WindowText, text);
        QProxyStyle::drawControl(element, &faded, painter, widget);
        return;
    }

    const auto* menu_item = qstyleoption_cast<const QStyleOptionMenuItem*>(option);
    if (element == CE_MenuItem && is_combo_item(menu_item, widget)) {
        draw_combo_item(menu_item, painter, widget);
        return;
    }
    QProxyStyle::drawControl(element, option, painter, widget);
}

void ApplicationStyle::drawComplexControl(ComplexControl control, const QStyleOptionComplex* option, QPainter* painter,
                                          const QWidget* widget) const {
    const auto* scroll_bar = qstyleoption_cast<const QStyleOptionSlider*>(option);
    if (control == CC_ScrollBar && scroll_bar != nullptr && is_overlay_scroll_bar(widget)) {
        draw_overlay_scroll_bar(scroll_bar, painter, widget);
        return;
    }
    const auto* combo_box = qstyleoption_cast<const QStyleOptionComboBox*>(option);
    if (control == CC_ComboBox && combo_box != nullptr) {
        draw_combo_box(combo_box, painter, widget);
        return;
    }
    QProxyStyle::drawComplexControl(control, option, painter, widget);
}

QSize ApplicationStyle::sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& contents_size,
                                         const QWidget* widget) const {
    QSize size = QProxyStyle::sizeFromContents(type, option, contents_size, widget);
    const auto* menu_item = qstyleoption_cast<const QStyleOptionMenuItem*>(option);
    if (type == CT_MenuItem && is_combo_item(menu_item, widget)) {
        const auto* combo_box = static_cast<const QComboBox*>(widget);
        const bool icons = !menu_item->icon.isNull() || has_icons(combo_box);
        int width = menu_item->fontMetrics.horizontalAdvance(menu_item->text) +
                    2 * (kComboItemInset + kComboItemTextPadding);
        if (icons) {
            width += combo_box->iconSize().width() + kComboItemIconGap;
        }
        int height = menu_item->fontMetrics.height() + 2 * kComboItemVerticalPadding;
        if (icons) {
            height = std::max(height, combo_box->iconSize().height() + 2);
        }
        return QSize(width, height);
    }
    // Dock tabs sit flush under CardBody; inner tabs remain pills.
    if (const auto* tab = qstyleoption_cast<const QStyleOptionTab*>(option);
        type == CT_TabBarTab && tab != nullptr && is_horizontal(tab->shape)) {
        if (is_dock_tab_bar(widget)) {
            QFont bold_font = widget != nullptr ? widget->font() : QFont();
            bold_font.setWeight(QFont::DemiBold);
            const QFontMetrics bold_metrics(bold_font);
            const bool has_icon = !tab->icon.isNull();
            const int icon_width = has_icon ? tab->iconSize.width() + kDockTabIconGap : 0;
            const int text_width = bold_metrics.size(Qt::TextShowMnemonic, tab->text).width();
            const int width = icon_width + text_width + 2 * (kDockTabTextPadding + qRound(kDockTabFilletRadius));
            const int height = std::max(tab->fontMetrics.height(), kPillIconSize) + kDockTabVerticalPadding;
            return QSize(width, height);
        }
        size.setHeight(pill_height(tab->fontMetrics) + 2 * kTabPillInsetY);
    }
    return size;
}

// An overlay scroll bar keeps off the ends of its strip as well as off its sides.
QRect ApplicationStyle::subControlRect(ComplexControl control, const QStyleOptionComplex* option,
                                       SubControl sub_control, const QWidget* widget) const {
    const auto* scroll_bar = qstyleoption_cast<const QStyleOptionSlider*>(option);
    if (control != CC_ScrollBar || scroll_bar == nullptr || !is_overlay_scroll_bar(widget)) {
        return QProxyStyle::subControlRect(control, option, sub_control, widget);
    }
    const QPoint inset =
        scroll_bar->orientation == Qt::Horizontal ? QPoint(kOverlayInset, 0) : QPoint(0, kOverlayInset);
    QStyleOptionSlider inner(*scroll_bar);
    inner.rect.setSize(inner.rect.size() - 2 * QSize(inset.x(), inset.y()));
    return QProxyStyle::subControlRect(control, &inner, sub_control, widget).translated(inset);
}

// The scroll arrows of a row of tabs stand at its two ends, each on the side
// it scrolls to; QTabBar takes the space between them for the tabs
// (QTabBarPrivate::normalizedScrollRect). No tears: the arrows mark the cut.
QRect ApplicationStyle::subElementRect(SubElement element, const QStyleOption* option, const QWidget* widget) const {
    const bool horizontal_tab_bar =
        qobject_cast<const QTabBar*>(widget) != nullptr && option->rect.width() >= option->rect.height();
    if (horizontal_tab_bar && element == SE_TabBarScrollLeftButton) {
        const int width = proxy()->pixelMetric(PM_TabBarScrollButtonWidth, nullptr, widget);
        return visualRect(widget->layoutDirection(), option->rect,
                          QRect(option->rect.left(), option->rect.top(), width, option->rect.height()));
    }
    if (horizontal_tab_bar && (element == SE_TabBarTearIndicatorLeft || element == SE_TabBarTearIndicatorRight)) {
        return {};
    }
    return QProxyStyle::subElementRect(element, option, widget);
}

// Qt lays transient scroll bars over the contents of their area
// (QAbstractScrollAreaPrivate::layoutChildren). A click on the narrow
// groove moves the bar there and drags it.
int ApplicationStyle::styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget,
                                QStyleHintReturn* return_data) const {
    if ((hint == SH_ScrollBar_Transient || hint == SH_ScrollBar_LeftClickAbsolutePosition) &&
        is_overlay_scroll_bar(widget)) {
        return 1;
    }
    // Lists and trees scroll by pixels, so the wheel moves them smoothly
    // (StyleFilter); by items it could only jump from row to row.
    if (hint == SH_ItemView_ScrollMode) {
        return QAbstractItemView::ScrollPerPixel;
    }
    return QProxyStyle::styleHint(hint, option, widget, return_data);
}

// Any overlap lays the scroll bar over the contents; the whole strip is taken.
int ApplicationStyle::pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const {
    if (metric == PM_DockWidgetSeparatorExtent) {
        return 2;
    }
    if (metric == PM_IndicatorWidth || metric == PM_IndicatorHeight) {
        return kCheckBoxSize;
    }
    if ((metric == PM_ScrollBarExtent || metric == PM_ScrollView_ScrollBarOverlap) && is_overlay_scroll_bar(widget)) {
        return kOverlayExtent;
    }
    if (metric == PM_ScrollBarSliderMin && is_overlay_scroll_bar(widget)) {
        return kOverlayMinLength;
    }
    // Keeps the items and the scroll arrows of the list of a combo box off its rounded corners.
    if (metric == PM_MenuVMargin && qobject_cast<const QComboBox*>(widget) != nullptr) {
        return kComboListVerticalMargin;
    }
    // Fusion lowers the names of the tabs that aren't current; the pill/top edge tells them apart instead.
    if (metric == PM_TabBarTabShiftVertical || metric == PM_TabBarTabShiftHorizontal) {
        return 0;
    }
    if (metric == PM_TabBarTabOverlap && is_dock_tab_bar(widget)) {
        return 0;
    }
    // Room for the pill around the name; dock tabs compute exact width in sizeFromContents.
    if (metric == PM_TabBarTabHSpace && !is_dock_tab_bar(widget)) {
        return kTabHorizontalSpace;
    }
    if (metric == PM_TabBarScrollButtonWidth) {
        return kTabScrollButtonWidth;
    }
    // The text of a list stays inside its rounded selection, under the header's.
    if (metric == PM_FocusFrameHMargin && in_list_block(widget)) {
        return kListItemTextMargin;
    }
    return QProxyStyle::pixelMetric(metric, option, widget);
}
}  // namespace wq::gui::style_parts
