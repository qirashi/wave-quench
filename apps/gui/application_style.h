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

// Altered source version: ApplicationStyle of Style.cpp of Texture Core
// (nvtt-converter), split out of style.cpp.

#pragma once

#include <QProxyStyle>
#include <QStyleFactory>
#include <QStyleOption>
#include <QTabBar>

class QComboBox;

namespace wq::gui::style_parts {
// Fusion with rounded fields, pill tabs, overlay scroll bars and check boxes
// drawn from resources/checkbox. The drawing of the controls is in
// application_style_draw.cpp.
class ApplicationStyle : public QProxyStyle {
public:
    ApplicationStyle() : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))) {}

    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                       const QWidget* widget) const override;

    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                     const QWidget* widget) const override;

    void drawComplexControl(ComplexControl control, const QStyleOptionComplex* option, QPainter* painter,
                            const QWidget* widget) const override;

    QSize sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& contents_size,
                           const QWidget* widget) const override;

    QRect subControlRect(ComplexControl control, const QStyleOptionComplex* option, SubControl sub_control,
                         const QWidget* widget) const override;
    QRect subElementRect(SubElement element, const QStyleOption* option, const QWidget* widget) const override;

    int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget,
                  QStyleHintReturn* return_data) const override;
    int pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const override;

private:
    static void draw_small_icon(QPainter* painter, const QRect& rect, const QString& name, const QColor& color);
    static void draw_check_box(const QStyleOption* option, QPainter* painter);
    static void draw_radio_button(const QStyleOption* option, QPainter* painter);
    static void draw_branch(const QStyleOption* option, QPainter* painter);
    void draw_menu_check_mark(const QStyleOptionMenuItem* menu_item, QPainter* painter, const QWidget* widget) const;
    void draw_button(const QStyleOptionButton* option, QPainter* painter) const;
    static void draw_tool_button(const QStyleOption* option, QPainter* painter);
    static void draw_tool_button_arrow_down(const QStyleOption* option, QPainter* painter);
    void draw_combo_box(const QStyleOptionComboBox* option, QPainter* painter, const QWidget* widget) const;
    static bool is_combo_item(const QStyleOptionMenuItem* menu_item, const QWidget* widget);
    static bool has_icons(const QComboBox* combo_box);
    static bool in_list_block(const QWidget* widget);
    void draw_list_item_panel(const QStyleOptionViewItem* item, QPainter* painter, const QWidget* widget) const;
    static void draw_combo_item(const QStyleOptionMenuItem* menu_item, QPainter* painter, const QWidget* widget);
    static bool is_horizontal(QTabBar::Shape shape);
    static bool is_dock_tab_bar(const QWidget* widget);
    void draw_tab(const QStyleOptionTab* tab, QPainter* painter) const;
    static void draw_dock_tab(const QStyleOptionTab* tab, QPainter* painter, const QWidget* widget);
    static void draw_dock_tab_label(const QStyleOptionTab* tab, QPainter* painter, const QWidget* widget);
    static const QTabBar* tab_scroll_bar(const QWidget* widget);
    static void draw_tab_scroll_panel(const QStyleOption* option, QPainter* painter, const QWidget* widget);
    static void draw_tab_scroll_arrow(const QStyleOption* option, QPainter* painter, bool left);
    void draw_overlay_scroll_bar(const QStyleOptionSlider* option, QPainter* painter, const QWidget* widget) const;
};
}  // namespace wq::gui::style_parts
