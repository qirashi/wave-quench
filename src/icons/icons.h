/* Copyright (c) 2024 Rick (rick 'at' gibbed 'dot' us)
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
 *
 * Altered source version: Qt 6 port of Steam Achievement Manager,
 * adapted for Texture Core, then for Wave Quench.
 */

#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

namespace wq::icons {
// Ready-made PNGs of resources/icons/<pixels>/<name>.png: white shapes drawn
// for each size, tinted with the current palette's text color at paint time,
// so they follow light/dark theme switches automatically.
QIcon get(const QString& name);
// The same in a color of its own (kinds of objects); disabled ones still fade.
QIcon get(const QString& name, const QColor& color);
// Resolve a palette-dependent color when painting the icon.
QIcon get(const QString& name, QColor (*color)());

// The icon of a kind of file: "library" for banks, "package", "logo" for .wem.
inline QString file_icon(int kind) {
    static const QString names[] = {QStringLiteral("library"), QStringLiteral("package"), QStringLiteral("logo")};
    return kind >= 0 && kind < 3 ? names[kind] : QStringLiteral("info");
}

template <class Kind>
QString file_icon(Kind kind) {
    return file_icon(static_cast<int>(kind));
}
}  // namespace wq::icons
