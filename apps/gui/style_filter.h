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

// Altered source version: StyleFilter of Style.cpp of Texture Core
// (nvtt-converter), split out of style.cpp.

#pragma once

#include <QObject>

class QComboBox;
class QWheelEvent;
class QWidget;

namespace wq::gui::style_parts {
// Attaches the overlay scroll bars, makes menus, tool tips and the lists of
// combo boxes translucent around their rounded corners, and scrolls with the
// mouse wheel smoothly.
class StyleFilter : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    static void make_translucent(QWidget* window);
    static void fit_combo_popup(const QComboBox* combo_box, QWidget* list);
    static bool smooth_wheel(QObject* object, QWheelEvent* wheel);
};
}  // namespace wq::gui::style_parts
