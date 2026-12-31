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

// Altered source version: the parts of Style.cpp of Texture Core
// (nvtt-converter) its pieces share, split out of style.cpp.

#pragma once

#include <QColor>
#include <QFontMetrics>
#include <QString>

#include <algorithm>

// What the files of the application style share (style.cpp, style_sheets,
// scroll_bars, style_filter, application_style): sizes, the scheme in use and
// shades of the window color. The windows use style.h.
namespace wq::gui::style_parts {
// Menus: the radius of their corners, and the size of the radio button of an
// item (the one the style picks is meant for regular-height items).
#ifdef _WIN32
constexpr int kMenuRadius = 6;
#else
constexpr int kMenuRadius = 0;
#endif
constexpr int kMenuIndicatorSize = 14;

// The small icons of resources/icons/12 (chevrons, check boxes).
constexpr int kSmallIconSize = 12;

// The check box: the size of its images, and the radius of their corners.
constexpr int kCheckBoxSize = kSmallIconSize;
constexpr int kCheckBoxRadius = 2;

// Fields (combo boxes and buttons): the radius of their corners.
constexpr int kFieldRadius = 4;
// Every pill (the tabs of a tab bar and of page_tabs.h, chips, segments):
// the space above and below its name, inside the 1px outline.
constexpr int kPillPaddingY = 2;
constexpr int kPillIconSize = 16;

// The height of every pill: a line of text (or an icon, if taller), the
// padding and the outline. Set as such, since a tool button and a tab bar
// add different margins of their own.
inline int pill_height(const QFontMetrics& metrics) {
    return std::max(metrics.height(), kPillIconSize) + 2 * kPillPaddingY + 2;
}
// A tab is a pill: the space around its name (Fusion's is 24) and how far
// the pill keeps from the tab's edges. The width of the arrows that scroll
// the tabs.
constexpr int kTabHorizontalSpace = 26;
constexpr int kTabPillInsetX = 2;
constexpr int kTabPillInsetY = 3;
constexpr int kTabScrollButtonWidth = 20;
// Tabified dock widget tabs ("bottom edge" style joined to CardBody).
constexpr int kDockTabTextPadding = 8;
constexpr int kDockTabIconGap = 5;
constexpr int kDockTabVerticalPadding = 8;
constexpr qreal kDockTabOuterMargin = 1.0;
constexpr qreal kDockTabCornerRadius = 6.0;
constexpr qreal kDockTabFilletRadius = 5.0;
constexpr qreal kDockTabEdgeThickness = 2.0;

inline qreal dock_tab_fillet(int tab_width) {
    return std::min<qreal>(kDockTabFilletRadius, std::max<qreal>(0.0, (tab_width - 24) / 4.0));
}
// A checked pill (a tab, a chip, a segment): the accent at this alpha.
constexpr int kPillCheckedAlpha = 70;
// The names of the tabs that are neither current nor hovered: their alpha.
constexpr int kTabFadedAlpha = 150;
// An item of the list of a combo box: its selection is inset from the sides and
// rounded after the items of a menu, and it is drawn directly without Fusion's
// wide menu gutter.
constexpr int kComboItemInset = 2;
constexpr int kComboItemTextPadding = 8;
constexpr int kComboItemIconGap = 6;
constexpr int kComboItemVerticalPadding = 2;
constexpr int kComboListVerticalMargin = 3;

// A list in a rounded block: how far its selection keeps from the sides, and its
// text from the item (one more comes on top in the style).
constexpr int kListItemInset = 4;
constexpr int kListItemTextMargin = 9;

// The scheme in use, and the accent color that goes with it.
struct Theme {
    bool dark = false;
    bool system_accent = false;
    QColor accent;
    // The list of a combo box, a shade lighter than a menu, and its outline.
    QColor combo_list;
    QColor combo_list_border;
};

// Set by apply_color_scheme.
Theme& theme();

inline QString color_name(const QColor& color) {
    return color.name(QColor::HexRgb);
}

// `from` with `alpha` of `to` over it, opaque.
QColor mix(const QColor& from, const QColor& to, int alpha);

// A pill under the cursor: a tab, a chip, a segment.
inline QColor pill_hover_fill(const QColor& window, bool dark) {
    return dark ? window.lighter(122) : window.darker(107);
}

// The outline of a pill that isn't checked: a tab, a chip, a segmented track.
inline QColor pill_line(const QColor& window, bool dark) {
    return dark ? window.lighter(135) : window.darker(118);
}

// Combo boxes and buttons, after the combo boxes of the Dark Modern theme of TArc.
struct FieldColors {
    QColor fill;
    QColor border;
    QColor hovered_fill;
    QColor hovered_border;
    QColor pressed_fill;
    QColor disabled_fill;
    QColor disabled_border;
};

FieldColors field_colors();

// The outline of the rounded blocks: lists, groups and tool bars.
inline QColor block_border_color(const QColor& window, bool dark) {
    return dark ? window.darker(139) : window.darker(118);
}

// Card workspace ground, header fill and header bottom divider.
inline QColor card_ground(const QColor& window, bool dark) {
    return dark ? window.darker(128) : window.darker(108);
}

inline QColor card_head_color(const QColor& window, bool dark) {
    return dark ? window.lighter(112) : window.darker(103);
}

inline QColor card_head_line(const QColor& window, bool dark) {
    return dark ? window.lighter(125) : window.darker(110);
}
}  // namespace wq::gui::style_parts
