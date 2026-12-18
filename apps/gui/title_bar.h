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

#pragma once

class QApplication;
class QDialog;
class QMainWindow;
class QMenuBar;
class QVBoxLayout;

namespace wq::gui {
// On Windows and Linux (X11 or Wayland), use the shared title bar for top-level Qt dialogs.
void install_dialog_title_bars(QApplication& app);

// On Windows and Linux (X11 or Wayland), the main window shares one row
// between its icon, menu bar, title and window buttons. Dragging its free
// space moves the window.
//
// Call it before the saved geometry is restored: the caption has to be gone by
// then, or the window would shift by its height on every launch.
//
// Other platforms use the system caption and the main window's menu bar.
void install_title_bar(QMainWindow* window, QMenuBar* menu_bar);

// Adds a custom bar to the top of a dialog's layout. When the dialog's title is what its
// "titleLead" property holds, a space and a name, the lead is shown in gray. The
// property is set before the title.
void install_title_bar(QDialog* dialog, QVBoxLayout& layout);
}  // namespace wq::gui
