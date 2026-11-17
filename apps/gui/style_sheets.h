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

// Altered source version: the palettes and style sheets of Style.cpp of
// Texture Core (nvtt-converter), split out of style.cpp.

#pragma once

#include <QColor>
#include <QPalette>
#include <QString>

namespace wq::gui::style_parts {
// The palettes of the dark ("Dark Modern") and the light theme.
QPalette theme_palette(const QColor& window, bool dark, const QColor& highlight);

// Menus in the manner of Visual Studio: the selection is a rounded block inset
// from the edges of the menu. Styling the box model of an item makes the menu
// draw the items itself (see ApplicationStyle::drawPrimitive).
QString menu_style(const QColor& background, const QColor& selected, const QColor& separator, const QColor& border);

// Tool tips are little menus: the same panel, with room around the text.
QString tool_tip_style(const QColor& background, const QColor& text, const QColor& border);

// The style is asked for the indicator of a checked item only (see
// ApplicationStyle::drawPrimitive), so the empty ones are painted here. The empty
// check box repeats its image, which a style sheet couldn't give the color of the
// text; the radio button repeats what Fusion paints around its dot.
QString menu_indicator_style(const QColor& window, bool dark);

// Rounded blocks: every tool bar of a window (the way Visual Studio has them),
// the caption in the title bar, the lists, the groups and the text panels.
// Lists are put into a block of their own (#listBlock) and are transparent, so
// the corners of the block stay visible; their headers are the ones of the
// lists of SAM. A group is a block with its title as the header row.
QString block_style(const QColor& window, bool dark, const QColor& accent);

// The labels of the inspector and the panels of Wave Quench.
QString view_style(const QColor& window, bool dark);

// The panels of the window are cards on a darker ground (card.h); the lists
// in them lie on the card itself. The transport's play button is round and
// filled.
QString card_style(const QColor& window, bool dark, const QColor& accent);

// Every slider: a thick bar in the accent, grey when it can't be moved.
QString slider_style(const QPalette& palette, const QColor& accent);

// The buttons of buttons.h: each answers the mouse over it and a press.
QString button_style(const QColor& window, bool dark, const QColor& accent);

// The tabs of page_tabs.h: the pills of draw_tab as buttons, the names of the
// tabs that aren't current faded as CE_TabBarTabLabel does.
QString tab_button_style(const QColor& window, bool dark, const QColor& accent, const QColor& text);
}  // namespace wq::gui::style_parts
