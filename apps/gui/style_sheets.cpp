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

#include "style_sheets.h"

#include "style.h"
#include "style_parts.h"

namespace wq::gui::style_parts {
namespace {
// Text over `background`: white over dark colors, black over light ones.
QColor text_over(const QColor& background, const QColor& dark) {
    return background.lightnessF() > 0.6 ? dark : QColor(Qt::white);
}
}  // namespace

// The palettes of the dark ("Dark Modern") and the light theme.
QPalette theme_palette(const QColor& window, bool dark, const QColor& highlight) {
    QPalette palette(window);
    const QColor text = dark ? QColor(0xF2, 0xF2, 0xF2) : QColor(Qt::black);
    const QColor disabled_text = dark ? QColor(0x75, 0x75, 0x75) : QColor(0x82, 0x82, 0x82);

    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::WindowText, dark ? text : QColor(0x25, 0x25, 0x25));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, disabled_text);
    palette.setColor(QPalette::Dark, window);
    palette.setColor(QPalette::Midlight, dark ? window.lighter(130) : window.darker(130));
    palette.setColor(QPalette::Mid, dark ? QColor(0x4C, 0x4C, 0x4C) : QColor(0xD3, 0xD3, 0xD3));
    palette.setColor(QPalette::Light, window);
    palette.setColor(QPalette::Disabled, QPalette::Light, window);

    palette.setColor(QPalette::Base, dark ? window.darker(130) : QColor(Qt::white));
    if (!dark) {
        palette.setColor(QPalette::Disabled, QPalette::Base, window);
    }
    palette.setColor(QPalette::AlternateBase, window);
    palette.setColor(QPalette::ToolTipBase, window);
    palette.setColor(QPalette::ToolTipText, text);
    palette.setColor(QPalette::PlaceholderText, disabled_text);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::Disabled, QPalette::Text, disabled_text);

    palette.setColor(QPalette::Button, window);
    palette.setColor(QPalette::ButtonText, dark ? text : text.lighter(130));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabled_text);
    palette.setColor(QPalette::BrightText, Qt::red);
    palette.setColor(QPalette::Link, dark ? QColor(0x2A, 0x82, 0xDA) : QColor(Qt::blue));

    palette.setColor(QPalette::Highlight, highlight);
    palette.setColor(QPalette::Accent, theme().accent);
    palette.setColor(QPalette::Inactive, QPalette::Highlight, dark ? disabled_text : window.darker(120));
    palette.setColor(QPalette::Disabled, QPalette::Highlight, dark ? disabled_text : window.darker(120));
    palette.setColor(QPalette::HighlightedText, text_over(highlight, text));
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, dark ? QColor(0xC0, 0xC0, 0xC0) : disabled_text);
    return palette;
}

// Menus in the manner of Visual Studio: the selection is a rounded block inset
// from the edges of the menu. Styling the box model of an item makes the menu
// draw the items itself (see ApplicationStyle::drawPrimitive).
QString menu_style(const QColor& background, const QColor& selected, const QColor& separator, const QColor& border) {
    return QStringLiteral(
               "QMenu { background: %1; border: 1px solid %4; border-radius: %5px; padding: 3px 0px; }\n"
               "QMenu::item { padding: 4px 24px 4px 12px; margin: 0px 3px; border-radius: 4px;"
               " background: transparent; }\n"
               "QMenu::item:selected { background: %2; }\n"
               "QMenu::icon { left: 6px; }\n"
               "QMenu::separator { height: 1px; margin: 2px 0px; background: %3; }\n"
               // The list of a combo box is a menu as well; its window and items
               // are drawn by ApplicationStyle. The popup layout already insets
               // the view by 2px so its border stays visible without double margin.
               "QComboBox QAbstractItemView { background: %6; selection-background-color: %2;"
               " border: none; outline: 0px; margin: 0px; }\n"
               "#busPickerPopup QTreeWidget { background: transparent; }\n")
        .arg(color_name(background), color_name(selected), color_name(separator), color_name(border))
        .arg(kMenuRadius)
        .arg(color_name(theme().combo_list));
}

// Tool tips are little menus: the same panel, with room around the text.
QString tool_tip_style(const QColor& background, const QColor& text, const QColor& border) {
    return QStringLiteral(
               "QToolTip { color: %1; background: %2; border: 1px solid %3; border-radius: %4px;"
               " padding: 3px 5px; }\n")
        .arg(color_name(text), color_name(background), color_name(border))
        .arg(kMenuRadius);
}

// The style is asked for the indicator of a checked item only (see
// ApplicationStyle::drawPrimitive), so the empty ones are painted here. The empty
// check box repeats its image, which a style sheet couldn't give the color of the
// text; the radio button repeats what Fusion paints around its dot.
QString menu_indicator_style(const QColor& window, bool dark) {
    const QColor text = dark ? QColor(0xF2, 0xF2, 0xF2) : QColor(0x25, 0x25, 0x25);
    const QColor muted = mix(window, text, dark ? 150 : 185);
    const QColor field = dark ? window.lighter(119) : window.lighter(106);
    // A size given to a subcontrol excludes its border, hence the 2 px less. The
    // check box is smaller than the radio button, and stands in the middle of its place.
    return QStringLiteral(
               "QMenu::indicator { left: 6px; width: %1px; height: %1px; }\n"
               "QMenu::indicator:non-exclusive { left: %2px; width: %3px; height: %3px; }\n"
               "QMenu::indicator:non-exclusive:unchecked { width: %4px; height: %4px;"
               " border: 1px solid %5; border-radius: %6px; }\n"
               "QMenu::indicator:exclusive:unchecked { width: %7px; height: %7px;"
               " border: 1px solid %8; border-radius: %9px; background: %10; }\n")
        .arg(kMenuIndicatorSize)
        .arg(6 + (kMenuIndicatorSize - kCheckBoxSize) / 2)
        .arg(kCheckBoxSize)
        .arg(kCheckBoxSize - 2)
        .arg(color_name(text))
        .arg(kCheckBoxRadius)
        .arg(kMenuIndicatorSize - 2)
        .arg(color_name(muted))
        .arg(kMenuIndicatorSize / 2)
        .arg(color_name(field));
}

// Rounded blocks: every tool bar of a window (the way Visual Studio has them),
// the caption in the title bar, the lists, the groups and the text panels.
// Lists are put into a block of their own (#listBlock) and are transparent, so
// the corners of the block stay visible; their headers are the ones of the
// lists of SAM. A group is a block with its title as the header row.
QString block_style(const QColor& window, bool dark, const QColor& accent) {
    const QColor toolBar = dark ? window.darker(102) : window.lighter(103);
    const QColor border = block_border_color(window, dark);
    const QColor caption = dark ? window.darker(105) : window.darker(103);
    // The text of the window, faded.
    const auto text_alpha = [dark](int alpha) {
        return dark ? QStringLiteral("rgba(242, 242, 242, %1)").arg(alpha)
                    : QStringLiteral("rgba(37, 37, 37, %1)").arg(alpha);
    };
    return QStringLiteral(
               "QMainWindow > QToolBar, QToolBar#mainToolBar { background: %1; border: 1px solid %2;"
               " border-radius: 4px; padding: 1px; spacing: 1px; }\n"
               // the same on all sides: QToolBarLayout insets the buttons by the
               // top margin, border and padding, a wider side margin pushes the
               // border over the last button
               "QMainWindow > QToolBar { margin: 1px; }\n"
               "#titleBarCaption { background: %3; border: 1px solid %2; }\n"
               "#listBlock, #textBlock, #graphBlock, #playbackPlanBlock { background: palette(base); border: 1px solid "
               "%2;"
               " border-radius: 8px; }\n"
               "#listBlock QAbstractItemView, #playbackPlanBlock QAbstractItemView, #graphBlock QGraphicsView"
               " { background: transparent; border: none; }\n"
               "#listBlock QListWidget { padding: 3px 0px; }\n"
               "QHeaderView { background: transparent; border: none; }\n"
               "QHeaderView::section { background: transparent; color: %4; border: none;"
               " border-bottom: 1px solid %5; padding: 2px 10px; }\n"
               "QGroupBox { background: palette(base); border: 1px solid %2; border-radius: 8px;"
               " margin-top: 0px; padding: 30px 4px 4px 4px; }\n"
               "QLineEdit[defaultValue=true], QComboBox[defaultValue=true] { color: %4; }\n"
               "QComboBox#propertyBus { background: transparent; padding: 2px 4px; border: 1px solid transparent;"
               " border-radius: 4px; }\n"
               "QComboBox#propertyBus:hover, QComboBox#propertyBus:focus { background: %5; border-color: %2; }\n"
               "QComboBox#propertyBus::drop-down { width: 0; border: none; }\n"
               "QComboBox#propertyBus::down-arrow { width: 0; height: 0; image: none; }\n"
               "QFrame#inspectorCard { background: palette(base); border: 1px solid %2; border-radius: 8px; padding: "
               "0; }\n"
               "QGroupBox::title { subcontrol-origin: padding; subcontrol-position: top left;"
               " color: %4; padding: 8px 10px 5px 10px; }\n"
               "QProgressBar { background: rgba(128, 128, 128, 50); border: none; border-radius: 4px; }\n"
               "QProgressBar::chunk { background: %6; border-radius: 4px; }\n")
        .arg(color_name(toolBar), color_name(border), color_name(caption), text_alpha(150), text_alpha(dark ? 26 : 30))
        .arg(color_name(accent));
}

// The labels of the inspector and the panels of Wave Quench.
QString view_style(const QColor& window, bool dark) {
    const QString faded = dark ? QStringLiteral("rgba(242, 242, 242, 150)") : QStringLiteral("rgba(37, 37, 37, 150)");
    const QColor tint = colors::modified_background();
    const QString modified_background =
        QStringLiteral("rgba(%1, %2, %3, %4)").arg(tint.red()).arg(tint.green()).arg(tint.blue()).arg(tint.alpha());
    return QStringLiteral(
               "QLabel#title { font-size: 12pt; font-weight: 600; }\n"
               "QLabel#sectionTitle { color: %1; font-weight: 600; padding-top: 6px; }\n"
               "QLabel#muted { color: %1; }\n"
               "QLabel#warning { color: %2; }\n"
               "QLineEdit[modifiedValue=true], QComboBox[modifiedValue=true], "
               "QComboBox#propertyBus[modifiedValue=true],"
               " QLabel[modifiedValue=true], QLabel#muted[modifiedValue=true] {"
               " color: %2; background-color: %4; font-weight: 600; }\n"
               "QLabel[modifiedValue=true] { border-radius: 3px; }\n"
               "QLabel#hint { color: %1; border: 1px dashed %3; border-radius: 6px; padding: 8px; }\n"
               "#textBlock QPlainTextEdit { background: transparent; border: none; }\n"
               "QSplitter::handle { background: transparent; }\n"
               "QMainWindow::separator { background: transparent; }\n")
        .arg(faded, color_name(colors::modified()),
             color_name(block_border_color(window, dark).lighter(dark ? 160 : 100)), modified_background);
}

// The panels of the window are cards on a darker ground (card.h); the lists
// in them lie on the card itself. The transport's play button is round and
// filled, the volume a thick bar.
QString card_style(const QColor& window, bool dark, const QColor& accent) {
    const QColor ground = dark ? window.darker(128) : window.darker(108);
    const QColor head = dark ? window.lighter(112) : window.darker(103);
    const QColor border = block_border_color(window, dark);
    const QColor line = dark ? window.lighter(125) : window.darker(110);
    const QColor accent_pressed = accent.darker(115);
    const QColor dark_text(0x25, 0x25, 0x25);
    const QString tint =
        QStringLiteral("rgba(%1, %2, %3, 70)").arg(accent.red()).arg(accent.green()).arg(accent.blue());
    return QStringLiteral(
               "QMainWindow#mainWindow, QMainWindow#centerWorkspace { background: %1; }\n"
               "#cardHead { background: %2; border: 1px solid %3; border-bottom: 1px solid %4;"
               " border-top-left-radius: 8px; border-top-right-radius: 8px; }\n"
               "#cardBody { background: palette(window); border: 1px solid %3; border-top: none;"
               " border-bottom-left-radius: 8px; border-bottom-right-radius: 8px; }\n"
               "#cardBody #listBlock, #cardBody #textBlock { background: transparent; border: none;"
               " border-radius: 0px; }\n"
               "QLabel#cardTitle { font-weight: 600; }\n"
               "#primaryButton { background: %5; border: 1px solid %6; border-radius: 6px; padding: 4px 12px;"
               " font-weight: 600; }\n"
               "#primaryButton:hover { background: %6; color: %7; }\n"
               "#primaryButton:pressed { background: %8; border-color: %8; color: %9; }\n"
               "#primaryButton:disabled { background: transparent; border-color: %4; color: palette(mid); }\n"
               "QToolBar #primaryButton { padding: 3px; }\n")
        .arg(color_name(ground), color_name(head), color_name(border), color_name(line), tint, color_name(accent),
             color_name(text_over(accent, dark_text)), color_name(accent_pressed),
             color_name(text_over(accent_pressed, dark_text)));
}

// Every slider is the volume's: a thick bar filled in the accent up to a
// round handle over a grey track, which shows on the window and on the
// base-filled panels alike; one that can't be moved is all grey.
QString slider_style(const QPalette& palette, const QColor& accent) {
    const QColor off_fill = palette.color(QPalette::Mid);
    const QColor window = palette.color(QPalette::Window);
    const bool dark = window.lightnessF() < 0.5;
    const auto soften = [&window](const QColor& color, qreal weight) {
        return QColor::fromRgbF(color.redF() * weight + window.redF() * (1 - weight),
                                color.greenF() * weight + window.greenF() * (1 - weight),
                                color.blueF() * weight + window.blueF() * (1 - weight));
    };
    const QColor fill = soften(accent, dark ? 0.85 : 0.65);
    const QColor off_handle = off_fill.lightnessF() < 0.5 ? off_fill.lighter(165) : off_fill.darker(135);
    return QStringLiteral(
               "QSlider:vertical { width: 22px; }\n"
               "QSlider:horizontal { height: 16px; }\n"
               "QSlider::groove { background: %2; border-radius: 4px; }\n"
               "QSlider::groove:vertical { width: 8px; }\n"
               "QSlider::groove:horizontal { height: 8px; }\n"
               "QSlider::sub-page:vertical, QSlider::add-page:horizontal { background: %2;"
               " border-radius: 4px; }\n"
               "QSlider::add-page:vertical, QSlider::sub-page:horizontal { background: %1; border-radius: 4px; }\n"
               "QSlider::add-page:vertical:disabled, QSlider::sub-page:horizontal:disabled { background: %2; }\n"
               "QSlider::handle { background: palette(window-text); border-radius: 7px; }\n"
               "QSlider::handle:vertical { height: 14px; margin: 0px -3px; }\n"
               "QSlider::handle:horizontal { width: 14px; margin: -3px 0px; }\n"
               "QSlider::handle:disabled { background: %3; }\n")
        .arg(color_name(fill), color_name(off_fill), color_name(off_handle));
}

// The buttons of buttons.h: each answers the mouse over it and a press.
QString button_style(const QColor& window, bool dark, const QColor& accent) {
    const QColor line = pill_line(window, dark);
    const QColor hover = pill_hover_fill(window, dark);
    const QColor pressed = dark ? window.lighter(140) : window.darker(115);
    const QColor track = dark ? window.darker(125) : window.darker(106);
    const auto rgba = [](const QColor& color, int alpha) {
        return QStringLiteral("rgba(%1, %2, %3, %4)").arg(color.red()).arg(color.green()).arg(color.blue()).arg(alpha);
    };
    return QStringLiteral(
               "QPushButton#chip { background: transparent; border: 1px solid %1; border-radius: 11px;"
               " padding: %10px 11px; }\n"
               "QPushButton#chip:hover { background: %2; }\n"
               "QPushButton#chip:pressed { background: %3; }\n"
               "QPushButton#chip:checked { background: %5; border-color: %6; }\n"
               "QPushButton#chip:checked:hover { background: %7; }\n"
               "QFrame#segmented { background: %4; border: 1px solid %1; border-radius: 8px; }\n"
               "QToolButton#segment { background: transparent; border: none; border-radius: 6px;"
               " padding: %11px 10px; }\n"
               "QToolButton#segment:hover { background: %2; }\n"
               "QToolButton#segment:pressed { background: %3; }\n"
               "QToolButton#segment:checked { background: %5; font-weight: 600; }\n"
               "QToolButton#segment:checked:hover { background: %7; }\n"
               "QToolButton#segment:disabled, QPushButton#chip:disabled { color: palette(mid); }\n"
               "QToolButton#segment:checked:disabled { background: %2; }\n"
               "QToolButton#playButton { background: %6; border: none; border-radius: 23px; }\n"
               "QToolButton#playButton:hover { background: %8; }\n"
               "QToolButton#playButton:pressed { background: %9; }\n"
               "QToolButton#playButton:disabled { background: %1; }\n"
               "QToolButton#roundButton { background: transparent; border: 1px solid %1; border-radius: 17px; }\n"
               "QToolButton#roundButton:hover { background: %2; border-color: %6; }\n"
               "QToolButton#roundButton:pressed { background: %3; }\n"
               "QToolButton#roundButton:checked { background: %5; border-color: %6; }\n"
               "QToolButton#roundButton:checked:hover { background: %7; }\n"
               "QToolButton#section-info, QToolButton#rangeToggle, QToolButton#propertyIcon"
               " { background: transparent; border: none; padding: 0; }\n"
               "QToolButton#section-info:hover, QToolButton#rangeToggle:hover, QToolButton#propertyIcon:hover"
               " { background: %2; border-radius: 4px; }\n"
               "QToolButton#bandHeader { background: transparent; border: none; padding: 3px 4px;"
               " color: palette(window-text); font-weight: 600; }\n"
               "QToolButton#bandHeader:hover { background: %2; border-radius: 4px; }\n"
               "QFrame#bandSeparator { background: %1; border: none; }\n"
               "QToolButton#barButton { background: transparent; border: 1px solid transparent;"
               " border-radius: 6px; padding: 3px; }\n"
               "QToolButton#barButton:hover { background: %2; border-color: %1; }\n"
               "QToolButton#barButton:pressed { background: %3; }\n")
        .arg(color_name(line), color_name(hover), color_name(pressed), color_name(track),
             rgba(accent, kPillCheckedAlpha), color_name(accent), rgba(accent, 110), color_name(accent.lighter(118)),
             color_name(accent.darker(115)))
        .arg(kPillPaddingY)
        .arg(kPillPaddingY + 1);  // a segment has no outline of its own
}

// The tabs of page_tabs.h: the pills of draw_tab as buttons, the names of the
// tabs that aren't current faded as CE_TabBarTabLabel does.
QString tab_button_style(const QColor& window, bool dark, const QColor& accent, const QColor& text) {
    const auto rgba = [](const QColor& color, int alpha) {
        return QStringLiteral("rgba(%1, %2, %3, %4)").arg(color.red()).arg(color.green()).arg(color.blue()).arg(alpha);
    };
    return QStringLiteral(
               "QToolButton#tab { background: transparent; border: 1px solid %6;"
               " border-radius: 11px; padding: %7px 10px; color: %1; }\n"
               "QToolButton#tab:hover { background: %2; color: %3; }\n"
               "QToolButton#tab:checked { background: %4; border-color: %5; color: %3; }\n")
        .arg(rgba(text, kTabFadedAlpha), color_name(pill_hover_fill(window, dark)), color_name(text),
             rgba(accent, kPillCheckedAlpha), color_name(accent), color_name(pill_line(window, dark)))
        .arg(kPillPaddingY);
}
}  // namespace wq::gui::style_parts
