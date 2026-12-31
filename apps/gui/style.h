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

// The look of Texture Core (nvtt-converter), shared with it: Style.cpp there
// is the original of style.cpp here.

#pragma once

#include <QColor>
#include <QFont>
#include <QStringView>

class QApplication;
class QWidget;

namespace wq::gui {
// Sets up the look of the application:
// - Fusion with Telegram-style scroll bars: the bars of a scroll area lie over
//   its contents instead of taking room beside them, show up while the area is
//   scrolled or hovered and fade away a second later;
// - animated mouse wheel scrolling in every scroll area that scrolls per pixel;
// - rounded, translucent menus with check boxes drawn like everywhere else.
void install_style(QApplication& app);

// Applies the palette and style sheet of the dark ("Dark Modern") or the light
// theme. `accent_name` selects a named preset ("iris", "mint", "coral", "blue");
// when empty, `system_accent` takes the selection and accent colors from Windows
// (and follows them when they change) instead of our blue.
void apply_color_scheme(bool dark, bool system_accent, QStringView accent_name = {});
QColor accent_color(QStringView accent_name, bool dark);

// Colors of the marks in the views, in a shade for the scheme in use.
namespace colors {
QColor text();
QColor muted();     // secondary text: types, offsets, banks
QColor modified();  // edited files, fields and .wem
QColor modified_background();  // tint behind changed values
QColor added();     // checks that passed
QColor error();     // missing files, parse errors
QColor event();     // kinds of the events tree
QColor action();
QColor container();
QColor sound();
}  // namespace colors

void mark_modified(QWidget& widget, bool modified = true);
QFont mono_font();
}  // namespace wq::gui
