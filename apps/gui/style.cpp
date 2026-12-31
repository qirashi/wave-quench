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

// Altered source version: Style.cpp of Texture Core (nvtt-converter), with
// the rules and colors of the Wave Quench views added (view_style, colors).

#include "style.h"

#include "application_style.h"
#include "style_filter.h"
#include "style_parts.h"
#include "style_sheets.h"

#include <QApplication>
#include <QFontDatabase>
#include <QStyle>
#include <QWidget>

#include <array>
#include <optional>

#ifdef _WIN32
#include <QAbstractNativeEventFilter>
#include <QTimer>

#include <windows.h>
#endif

namespace wq::gui {
namespace style_parts {
Theme& theme() {
    static Theme theme;
    return theme;
}

// `from` with `alpha` of `to` over it, opaque.
QColor mix(const QColor& from, const QColor& to, int alpha) {
    const auto channel = [alpha](int a, int b) { return (a * (255 - alpha) + b * alpha + 127) / 255; };
    return QColor(channel(from.red(), to.red()), channel(from.green(), to.green()), channel(from.blue(), to.blue()));
}

FieldColors field_colors() {
    const QColor window = QApplication::palette().color(QPalette::Window);
    if (theme().dark) {
        return {window.lighter(119), window.lighter(154), window.lighter(135), window.lighter(182),
                window.lighter(109), window.lighter(107), window.lighter(126)};
    }
    return {window.lighter(106), window.darker(122), window.lighter(106),
            window.darker(140),  window.darker(104), window,
            window.darker(110)};
}
}  // namespace style_parts

using namespace style_parts;

namespace {
std::array<QColor, 7> accent_shades(const QColor& accent) {
    return {accent.lighter(190), accent.lighter(160), accent.lighter(130), accent,
            accent.darker(120),  accent.darker(145),  accent.darker(175)};
}

std::optional<QColor> preset_accent(QStringView name, bool dark) {
    if (name == QLatin1StringView("iris")) {
        return dark ? QColor(0x9D, 0x94, 0xFF) : QColor(0x61, 0x49, 0xCD);
    }
    if (name == QLatin1StringView("mint")) {
        return dark ? QColor(0x58, 0xD9, 0xC1) : QColor(0x00, 0x79, 0x64);
    }
    if (name == QLatin1StringView("coral")) {
        return dark ? QColor(0xFF, 0x99, 0x7C) : QColor(0xB9, 0x3C, 0x1B);
    }
    if (name == QLatin1StringView("blue")) {
        return dark ? QColor(0x65, 0xA6, 0xFF) : QColor(0x21, 0x65, 0xCB);
    }
    return std::nullopt;
}

#ifdef _WIN32
// Windows' accent color in the shades it uses itself, from light to dark:
// Light3, Light2, Light1, the accent, Dark1, Dark2, Dark3.
std::optional<std::array<QColor, 7>> system_accent_shades() {
    std::array<QColor, 7> shades;
    BYTE palette[32] = {};
    DWORD size = sizeof(palette);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                     L"AccentPalette", RRF_RT_REG_BINARY, nullptr, palette, &size) == ERROR_SUCCESS &&
        size >= 4 * shades.size()) {
        for (size_t i = 0; i < shades.size(); ++i) {
            shades[i] = QColor(palette[4 * i], palette[4 * i + 1], palette[4 * i + 2]);
        }
        return shades;
    }

    // Older systems only have the accent itself, as 0xAABBGGRR.
    DWORD abgr = 0;
    size = sizeof(abgr);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor", RRF_RT_REG_DWORD, nullptr,
                     &abgr, &size) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    const QColor accent(abgr & 0xFF, (abgr >> 8) & 0xFF, (abgr >> 16) & 0xFF);
    return accent_shades(accent);
}

// Windows tells the windows when the accent color changes; the palette is
// rebuilt once all of them (and Qt) have had the message.
class AccentFilter : public QAbstractNativeEventFilter {
public:
    bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override {
        const MSG* msg = static_cast<const MSG*>(message);
        if (msg->message != WM_SETTINGCHANGE || msg->lParam == 0 || !theme().system_accent || pending_ ||
            std::wcscmp(reinterpret_cast<const wchar_t*>(msg->lParam), L"ImmersiveColorSet") != 0) {
            return false;
        }
        pending_ = true;
        QTimer::singleShot(0, qApp, [this] {
            pending_ = false;
            if (!theme().system_accent) {
                return;
            }
            apply_color_scheme(theme().dark, true);
        });
        return false;
    }

private:
    bool pending_ = false;
};
#else
QColor desktop_accent;

std::optional<std::array<QColor, 7>> system_accent_shades() {
    if (!desktop_accent.isValid()) {
        return std::nullopt;
    }
    return accent_shades(desktop_accent);
}
#endif
}  // namespace

namespace colors {
QColor text() {
    return QApplication::palette().color(QPalette::WindowText);
}

QColor muted() {
    return mix(QApplication::palette().color(QPalette::Window), text(), theme().dark ? 150 : 185);
}

QColor modified() {
    return theme().dark ? QColor(0xF0, 0xC0, 0x71) : QColor(0x8C, 0x53, 0x00);
}

QColor modified_background() {
    QColor tint = modified();
    tint.setAlpha(theme().dark ? 64 : 48);
    return tint;
}

QColor added() {
    return theme().dark ? QColor(0x8F, 0xDC, 0xA0) : QColor(0x1E, 0x7B, 0x34);
}

QColor error() {
    return theme().dark ? QColor(0xF2, 0x8B, 0x82) : QColor(0xC4, 0x2B, 0x1C);
}

QColor event() {
    return theme().dark ? QColor(0xC5, 0x9B, 0xFF) : QColor(0x7A, 0x3E, 0xC2);
}

QColor action() {
    return theme().dark ? QColor(0x7F, 0xB0, 0xFF) : QColor(0x20, 0x56, 0xB8);
}

QColor container() {
    return theme().dark ? QColor(0x6F, 0xD3, 0xC8) : QColor(0x0E, 0x7C, 0x72);
}

QColor sound() {
    return added();
}
}  // namespace colors

void mark_modified(QWidget& widget, bool modified) {
    if (widget.property("modifiedValue").toBool() == modified) {
        return;
    }
    widget.setProperty("modifiedValue", modified);
    widget.style()->unpolish(&widget);
    widget.style()->polish(&widget);
    widget.update();
}

QFont mono_font() {
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPointSizeF(QApplication::font().pointSizeF());
    return font;
}

void install_style(QApplication& app) {
#ifndef _WIN32
    desktop_accent = app.palette().color(QPalette::Accent);
#endif
    QApplication::setStyle(new ApplicationStyle);
    app.installEventFilter(new StyleFilter(&app));
#ifdef _WIN32
    app.installNativeEventFilter(new AccentFilter);
#endif
}

QColor accent_color(QStringView accent_name, bool dark) {
    if (const auto preset = preset_accent(accent_name, dark)) {
        return *preset;
    }
    if (const auto shades = system_accent_shades()) {
        return dark ? (*shades)[2] : (*shades)[3];
    }
    return QColor(0x3B, 0x82, 0xF6);
}

void apply_color_scheme(bool dark, bool system_accent, QStringView accent_name) {
    theme().dark = dark;

    const QColor window = dark ? QColor(0x2B, 0x2B, 0x2B) : QColor(0xF0, 0xF0, 0xF0);
    const QColor menu = dark ? window.darker(115) : window.lighter(104);
    const QColor menu_border = dark ? window.lighter(140) : window.darker(125);
    const QColor menu_selected = dark ? window.lighter(125) : window.darker(108);
    const QColor menu_separator = dark ? window.lighter(130) : window.darker(112);

    // Named preset overrides the system accent; otherwise follow Windows when requested.
    QColor highlight = dark ? QColor(0x37, 0x63, 0xAD) : QColor(0x88, 0xBB, 0xFF);
    if (const auto preset = preset_accent(accent_name, dark)) {
        theme().system_accent = false;
        theme().accent = *preset;
        highlight = mix(window, *preset, dark ? 125 : 75);
    } else {
        theme().system_accent = system_accent;
        theme().accent = QColor(0x3B, 0x82, 0xF6);
        if (const auto shades = system_accent ? system_accent_shades() : std::nullopt) {
            highlight = dark ? (*shades)[3] : (*shades)[0];
            theme().accent = dark ? (*shades)[2] : (*shades)[3];
        }
    }

    theme().combo_list = menu.lighter(110);
    theme().combo_list_border = menu_border;

    const QPalette palette = theme_palette(window, dark, highlight);
    const QString sheet =
        menu_style(menu, menu_selected, menu_separator, menu_border) + menu_indicator_style(window, dark) +
        block_style(window, dark, theme().accent) +
        tool_tip_style(menu, dark ? QColor(0xE0, 0xE0, 0xE0) : QColor(0x25, 0x25, 0x25), menu_border) +
        view_style(window, dark) + card_style(window, dark, theme().accent) +
        button_style(window, dark, theme().accent) + slider_style(palette, theme().accent) +
        tab_button_style(window, dark, theme().accent, palette.color(QPalette::WindowText));

    QApplication::setPalette(palette);
    qApp->setStyleSheet(sheet);
}
}  // namespace wq::gui
