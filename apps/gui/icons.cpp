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

#include "icons.h"

#include <QApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPixmapCache>
#include <QSvgRenderer>

namespace wq::gui::icons
{
namespace
{
// 24x24 stroke icons. `%1` is replaced with the stroke color.
const QHash<QString, const char *> &shapes()
{
    static const QHash<QString, const char *> table = {
        {QStringLiteral("open"), R"(<path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v1"/><path d="M3 7v11a2 2 0 0 0 2 2h12.5a2 2 0 0 0 1.9-1.4L22 12H7.5a2 2 0 0 0-1.9 1.4L3 20"/>)"},
        {QStringLiteral("save"),
         R"(<path d="M5 3h11l3 3v13a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2z"/><path d="M7 3v5h8V3"/><path d="M7 21v-7h10v7"/>)"},
        {QStringLiteral("save-as"),
         R"(<path d="M12 21H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h11l3 3v5"/><path d="M7 3v5h8V3"/><path d="M7 21v-6h5"/><path d="M18.5 14.5v7"/><path d="M15 18h7"/>)"},
        {QStringLiteral("exit"),
         R"(<path d="M9 21H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h4"/><path d="M16 17l5-5-5-5"/><path d="M21 12H9"/>)"},
        {QStringLiteral("language"),
         R"(<circle cx="12" cy="12" r="9"/><path d="M3 12h18"/><path d="M12 3c2.5 2.5 3.8 5.5 3.8 9s-1.3 6.5-3.8 9c-2.5-2.5-3.8-5.5-3.8-9s1.3-6.5 3.8-9z"/>)"},
        {QStringLiteral("theme"), R"(<circle cx="12" cy="12" r="9"/><path d="M12 3a9 9 0 0 1 0 18z" fill="%1"/>)"},
        {QStringLiteral("library"), R"(<path d="M12 3l9 5-9 5-9-5z"/><path d="M3 12.5l9 5 9-5"/><path d="M3 17l9 5 9-5"/>)"},
        {QStringLiteral("encode"),
         R"(<rect x="3" y="3" width="7" height="7" rx="1"/><rect x="14" y="3" width="7" height="7" rx="1"/><rect x="3" y="14" width="7" height="7" rx="1"/><path d="M14 17.5h7"/><path d="M18 14.5l3 3-3 3"/>)"},
        {QStringLiteral("close"), R"(<path d="M6 6l12 12"/><path d="M18 6L6 18"/>)"},
        {QStringLiteral("add"), R"(<path d="M12 5v14"/><path d="M5 12h14"/>)"},
        {QStringLiteral("delete"),
         R"(<path d="M3 6h18"/><path d="M19 6v14a2 2 0 0 1-2 2H7a2 2 0 0 1-2-2V6"/><path d="M8 6V4a2 2 0 0 1 2-2h4a2 2 0 0 1 2 2v2"/>)"},
        {QStringLiteral("undo"), R"(<path d="M9 14L4 9l5-5"/><path d="M4 9h10.5a5.5 5.5 0 0 1 0 11H11"/>)"},
        {QStringLiteral("redo"), R"(<path d="M15 14l5-5-5-5"/><path d="M20 9H9.5a5.5 5.5 0 0 0 0 11H13"/>)"},
        {QStringLiteral("rotate-left"),
         R"(<rect x="4" y="10" width="10" height="10" rx="1.5"/><path d="M9 4.5h5.5a5 5 0 0 1 5 5V13"/><path d="M11.5 2l-2.5 2.5 2.5 2.5"/>)"},
        {QStringLiteral("rotate-right"),
         R"(<rect x="10" y="10" width="10" height="10" rx="1.5"/><path d="M15 4.5H9.5a5 5 0 0 0-5 5V13"/><path d="M12.5 2l2.5 2.5-2.5 2.5"/>)"},
        {QStringLiteral("flip-horizontal"),
         R"(<path d="M3 7l6 5-6 5z"/><path d="M21 7l-6 5 6 5z"/><path d="M12 3v2"/><path d="M12 9.5v2"/><path d="M12 16v2"/><path d="M12 21v.01"/>)"},
        {QStringLiteral("flip-vertical"),
         R"(<path d="M7 3l5 6 5-6z"/><path d="M7 21l5-6 5 6z"/><path d="M3 12h2"/><path d="M9.5 12h2"/><path d="M16 12h2"/><path d="M21 12h.01"/>)"},
        {QStringLiteral("fit"),
         R"(<path d="M3 8V4.5A1.5 1.5 0 0 1 4.5 3H8"/><path d="M16 3h3.5A1.5 1.5 0 0 1 21 4.5V8"/><path d="M21 16v3.5a1.5 1.5 0 0 1-1.5 1.5H16"/><path d="M8 21H4.5A1.5 1.5 0 0 1 3 19.5V16"/><rect x="7.5" y="7.5" width="9" height="9" rx="1"/>)"},
        {QStringLiteral("info"), R"(<circle cx="12" cy="12" r="9"/><path d="M12 11v6"/><path d="M12 7.5h.01"/>)"},
        // Wave Quench
        {QStringLiteral("logo"),
         R"(<path d="M3 12h2"/><path d="M7 8v8"/><path d="M11 4v16"/><path d="M15 7v10"/><path d="M19 10v4"/><path d="M21 12h.01"/>)"},
        {QStringLiteral("open-folder"),
         R"(<path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/><path d="M12 11v6"/><path d="M9 14h6"/>)"},
        {QStringLiteral("events"), R"(<path d="M13 3L5 14h6l-1 7 8-11h-6z"/>)"},
        {QStringLiteral("tree"),
         R"(<rect x="3" y="3" width="6" height="5" rx="1"/><rect x="13" y="10" width="8" height="4" rx="1"/><rect x="13" y="17" width="8" height="4" rx="1"/><path d="M6 8v11h7"/><path d="M6 12h7"/>)"},
        {QStringLiteral("package"),
         R"(<path d="M12 3l8 4.5v9L12 21l-8-4.5v-9z"/><path d="M4 7.5l8 4.5 8-4.5"/><path d="M12 12v9"/>)"},
        {QStringLiteral("changes"),
         R"(<path d="M4 20h4L19 9a2.8 2.8 0 0 0-4-4L4 16z"/><path d="M13.5 6.5l4 4"/><path d="M14 20h6"/>)"},
        {QStringLiteral("extract"),
         R"(<path d="M12 3v12"/><path d="M7 10l5 5 5-5"/><path d="M4 17v2a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-2"/>)"},
        {QStringLiteral("replace"),
         R"(<path d="M4 9h13"/><path d="M14 5l4 4-4 4"/><path d="M20 15H7"/><path d="M10 11l-4 4 4 4"/>)"},
        {QStringLiteral("dump"),
         R"(<path d="M14 3H7a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V8z"/><path d="M14 3v5h5"/><path d="M10 12l-2 2.5 2 2.5"/><path d="M14 12l2 2.5-2 2.5"/>)"},
        {QStringLiteral("search"), R"(<circle cx="11" cy="11" r="6.5"/><path d="M20 20l-4.3-4.3"/>)"},
        {QStringLiteral("play"), R"(<path d="M8 5.5v13l10.5-6.5z" fill="%1"/>)"},
        {QStringLiteral("stop"), R"(<rect x="6.5" y="6.5" width="11" height="11" rx="1.5" fill="%1"/>)"},
        {QStringLiteral("loop"),
         R"(<path d="M17 2.5l3 3-3 3"/><path d="M4 11V9.5a4 4 0 0 1 4-4h12"/><path d="M7 21.5l-3-3 3-3"/><path d="M20 13v1.5a4 4 0 0 1-4 4H4"/>)"},
        {QStringLiteral("up"), R"(<path d="M12 19V5"/><path d="M6 11l6-6 6 6"/>)"},
        {QStringLiteral("expand-all"), R"(<path d="M7 6l5 5 5-5"/><path d="M7 13l5 5 5-5"/>)"},
        {QStringLiteral("collapse-all"), R"(<path d="M7 11l5-5 5 5"/><path d="M7 18l5-5 5 5"/>)"},
        // kinds of bank objects
        {QStringLiteral("folder"),
         R"(<path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/>)"},
        {QStringLiteral("action"), R"(<path d="M4 12h11"/><path d="M11 7l5 5-5 5"/><path d="M20 5v14"/>)"},
        {QStringLiteral("random"),
         R"(<rect x="4" y="4" width="16" height="16" rx="3"/><path d="M9 9h.01"/><path d="M15 15h.01"/><path d="M15 9h.01"/><path d="M9 15h.01"/><path d="M12 12h.01"/>)"},
        {QStringLiteral("sequence"),
         R"(<path d="M10 6h10"/><path d="M10 12h10"/><path d="M10 18h10"/><path d="M4 5l1.5-1v5"/><path d="M4 15.5a1.5 1.5 0 0 1 3 0c0 1.2-3 2-3 3.5h3"/>)"},
        {QStringLiteral("switch"),
         R"(<circle cx="6" cy="6" r="2.5"/><circle cx="6" cy="18" r="2.5"/><circle cx="18" cy="8" r="2.5"/><path d="M6 8.5v7"/><path d="M18 10.5a6 6 0 0 1-6 6H8.5"/>)"},
        {QStringLiteral("blend"), R"(<circle cx="9" cy="12" r="5.5"/><circle cx="15" cy="12" r="5.5"/>)"},
        {QStringLiteral("mixer"),
         R"(<path d="M6 4v16"/><path d="M12 4v16"/><path d="M18 4v16"/><rect x="4" y="13" width="4" height="3" rx="1"/><rect x="10" y="7" width="4" height="3" rx="1"/><rect x="16" y="11" width="4" height="3" rx="1"/>)"},
        {QStringLiteral("sound"), R"(<path d="M4 9.5h3.5L12 6v12l-4.5-3.5H4z"/><path d="M15.5 9.5a3.5 3.5 0 0 1 0 5"/>)"},
        {QStringLiteral("music"),
         R"(<path d="M9 18V5.5l11-2V16"/><circle cx="6.5" cy="18" r="2.5"/><circle cx="17.5" cy="16" r="2.5"/>)"},
        {QStringLiteral("music-segment"),
         R"(<path d="M4 4v16"/><path d="M20 4v16"/><path d="M8 9v6"/><path d="M12 6.5v11"/><path d="M16 9.5v5"/>)"},
        {QStringLiteral("music-playlist"),
         R"(<path d="M3 6h11"/><path d="M3 11h11"/><path d="M3 16h6"/><path d="M15 18V9l6-1.5v9"/><circle cx="13" cy="18" r="2"/><circle cx="19" cy="16.5" r="2"/>)"},
        {QStringLiteral("music-switch"),
         R"(<circle cx="5" cy="5.5" r="2.5"/><circle cx="5" cy="18.5" r="2.5"/><path d="M5 8v8"/><path d="M7.5 5.5H10"/><path d="M15 18V7l6-1.5v10"/><circle cx="13" cy="18" r="2"/><circle cx="19" cy="15.5" r="2"/>)"},
        {QStringLiteral("bus"),
         R"(<rect x="3" y="5" width="18" height="14" rx="2"/><path d="M7.5 15v-3"/><path d="M12 15V9"/><path d="M16.5 15v-5"/>)"},
        {QStringLiteral("state"), R"(<path d="M5 21V4"/><path d="M5 4h12l-2.5 4L17 12H5"/>)"},
        {QStringLiteral("object"), R"(<rect x="5" y="5" width="14" height="14" rx="2.5"/>)"},
        {QStringLiteral("wem"), R"(<path d="M3 12h2l2-6 3 12 3-9 2 6 2-3h4"/>)"},
        {QStringLiteral("volume"),
         R"(<path d="M4 9.5h3.5L12 6v12l-4.5-3.5H4z"/><path d="M15.5 9.5a3.5 3.5 0 0 1 0 5"/><path d="M18 7a7 7 0 0 1 0 10"/>)"},
        {QStringLiteral("volume-off"),
         R"(<path d="M4 9.5h3.5L12 6v12l-4.5-3.5H4z"/><path d="M16 10l4 4"/><path d="M20 10l-4 4"/>)"},
        {QStringLiteral("pause"),
         R"(<rect x="6.5" y="5.5" width="3.5" height="13" rx="1" fill="%1"/><rect x="14" y="5.5" width="3.5" height="13" rx="1" fill="%1"/>)"},
        {QStringLiteral("log"), R"(<path d="M8 6h12"/><path d="M8 12h12"/><path d="M8 18h12"/><path d="M4 6h.01"/><path d="M4 12h.01"/><path d="M4 18h.01"/>)"},
    };
    return table;
}

QByteArray svgFor(const QString &name, const QColor &color)
{
    const char *shape = shapes().value(name, shapes().value(QStringLiteral("info")));
    const QString colorName = color.name(QColor::HexRgb);
    const QString body = QString::fromUtf8(shape).replace(QLatin1StringView("%1"), colorName);
    return QStringLiteral(R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="%1" )"
                          R"(opacity="%2" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round">%3</svg>)")
        .arg(colorName, QString::number(color.alphaF()), body)
        .toUtf8();
}

class SvgIconEngine : public QIconEngine
{
public:
    explicit SvgIconEngine(const QString &name, const QColor &color = {}) : m_name(name), m_color(color) {}

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
    {
        const qreal dpr = painter->device() != nullptr ? painter->device()->devicePixelRatioF() : 1.0;
        painter->drawPixmap(rect, render(rect.size(), dpr, mode, state));
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        return render(size, 1.0, mode, state);
    }

    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state, qreal scale) override
    {
        return render(size, scale, mode, state);
    }

    QIconEngine *clone() const override { return new SvgIconEngine(m_name, m_color); }

    QString key() const override { return QStringLiteral("wq-svg"); }

    bool isNull() override { return false; }

private:
    QColor colorFor(QIcon::Mode mode) const
    {
        const QPalette palette = QApplication::palette();
        if (mode == QIcon::Disabled)
        {
            QColor color = palette.color(QPalette::Disabled, QPalette::ButtonText);
            color.setAlphaF(color.alphaF() * 0.45f);
            return color;
        }
        if (m_color.isValid())
        {
            return m_color;
        }
        if (mode == QIcon::Selected)
        {
            return palette.color(QPalette::Active, QPalette::HighlightedText);
        }
        return palette.color(QPalette::Active, QPalette::ButtonText);
    }

    QPixmap render(const QSize &size, qreal dpr, QIcon::Mode mode, QIcon::State) const
    {
        const QColor color = colorFor(mode);
        const QString cacheKey = QStringLiteral("wq-icon:%1:%2:%3x%4@%5")
                                     .arg(m_name, color.name(QColor::HexArgb))
                                     .arg(size.width())
                                     .arg(size.height())
                                     .arg(dpr);
        QPixmap pixmap;
        if (QPixmapCache::find(cacheKey, &pixmap))
        {
            return pixmap;
        }

        pixmap = QPixmap(size * dpr);
        pixmap.setDevicePixelRatio(dpr);
        pixmap.fill(Qt::transparent);
        QSvgRenderer renderer(svgFor(m_name, color));
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        const int side = qMin(size.width(), size.height());
        const QRectF target((size.width() - side) / 2.0, (size.height() - side) / 2.0, side, side);
        renderer.render(&painter, target);
        painter.end();

        QPixmapCache::insert(cacheKey, pixmap);
        return pixmap;
    }

    QString m_name;
    QColor m_color; // none: the text color of the palette
};
} // namespace

QIcon get(const QString &name)
{
    return QIcon(new SvgIconEngine(name));
}

QIcon get(const QString &name, const QColor &color)
{
    return QIcon(new SvgIconEngine(name, color));
}
} // namespace wq::gui::icons
