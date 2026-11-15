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
#include <QFile>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPixmapCache>
#include <QSvgRenderer>

#include <algorithm>

namespace wq::gui::icons {
namespace {
// Codicons (resources/codicons, CC BY 4.0): filled outlines on a 16x16 pixel
// grid. Our name -> the file name of the Codicon.
const QHash<QString, QString>& codicons() {
    static const QHash<QString, QString> table = {
        {QStringLiteral("open"), QStringLiteral("folder-opened")},
        {QStringLiteral("add-file"), QStringLiteral("new-file")},
        {QStringLiteral("open-folder"), QStringLiteral("new-folder")},
        {QStringLiteral("folder"), QStringLiteral("folder")},
        {QStringLiteral("save"), QStringLiteral("save")},
        {QStringLiteral("save-as"), QStringLiteral("save-as")},
        {QStringLiteral("extract"), QStringLiteral("download")},
        {QStringLiteral("close"), QStringLiteral("close")},
        {QStringLiteral("exit"), QStringLiteral("sign-out")},
        {QStringLiteral("dump"), QStringLiteral("file-code")},
        {QStringLiteral("undo"), QStringLiteral("discard")},
        {QStringLiteral("redo"), QStringLiteral("redo")},
        {QStringLiteral("replace"), QStringLiteral("arrow-swap")},
        {QStringLiteral("search"), QStringLiteral("search")},
        {QStringLiteral("encode"), QStringLiteral("music")},
        {QStringLiteral("events"), QStringLiteral("symbol-event")},
        {QStringLiteral("package"), QStringLiteral("package")},
        {QStringLiteral("fit"), QStringLiteral("screen-normal")},
        {QStringLiteral("theme"), QStringLiteral("color-mode")},
        {QStringLiteral("language"), QStringLiteral("globe")},
        {QStringLiteral("info"), QStringLiteral("info")},
        {QStringLiteral("library"), QStringLiteral("library")},
        {QStringLiteral("delete"), QStringLiteral("trash")},
        {QStringLiteral("add"), QStringLiteral("add")},
        {QStringLiteral("log"), QStringLiteral("output")},
        {QStringLiteral("changes"), QStringLiteral("edit")},
        {QStringLiteral("up"), QStringLiteral("arrow-up")},
        {QStringLiteral("expand-all"), QStringLiteral("expand-all")},
        {QStringLiteral("collapse-all"), QStringLiteral("collapse-all")},
        {QStringLiteral("filter"), QStringLiteral("filter")},
        {QStringLiteral("filter-on"), QStringLiteral("filter-filled")},
    };
    return table;
}

// 24x24 stroke icons for what Codicons have no match for (kinds of objects,
// the player). `%1` is replaced with the stroke color.
const QHash<QString, const char*>& shapes() {
    static const QHash<QString, const char*> table = {
        {QStringLiteral("rotate-left"),
         R"(<rect x="4" y="10" width="10" height="10" rx="1.5"/><path d="M9 4.5h5.5a5 5 0 0 1 5 5V13"/><path d="M11.5 2l-2.5 2.5 2.5 2.5"/>)"},
        {QStringLiteral("rotate-right"),
         R"(<rect x="10" y="10" width="10" height="10" rx="1.5"/><path d="M15 4.5H9.5a5 5 0 0 0-5 5V13"/><path d="M12.5 2l2.5 2.5-2.5 2.5"/>)"},
        {QStringLiteral("flip-horizontal"),
         R"(<path d="M3 7l6 5-6 5z"/><path d="M21 7l-6 5 6 5z"/><path d="M12 3v2"/><path d="M12 9.5v2"/><path d="M12 16v2"/><path d="M12 21v.01"/>)"},
        {QStringLiteral("flip-vertical"),
         R"(<path d="M7 3l5 6 5-6z"/><path d="M7 21l5-6 5 6z"/><path d="M3 12h2"/><path d="M9.5 12h2"/><path d="M16 12h2"/><path d="M21 12h.01"/>)"},
        // Wave Quench
        {QStringLiteral("logo"),
         R"(<path d="M3 12h2"/><path d="M7 8v8"/><path d="M11 4v16"/><path d="M15 7v10"/><path d="M19 10v4"/><path d="M21 12h.01"/>)"},
        {QStringLiteral("tree"),
         R"(<rect x="3" y="3" width="6" height="5" rx="1"/><rect x="13" y="10" width="8" height="4" rx="1"/><rect x="13" y="17" width="8" height="4" rx="1"/><path d="M6 8v11h7"/><path d="M6 12h7"/>)"},
        {QStringLiteral("play"), R"(<path d="M8 5.5v13l10.5-6.5z" fill="%1"/>)"},
        {QStringLiteral("stop"), R"(<rect x="6.5" y="6.5" width="11" height="11" rx="1.5" fill="%1"/>)"},
        // kinds of bank objects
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
        {QStringLiteral("sound"),
         R"(<path d="M4 9.5h3.5L12 6v12l-4.5-3.5H4z"/><path d="M15.5 9.5a3.5 3.5 0 0 1 0 5"/>)"},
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
        // the bus with a send leaving it
        {QStringLiteral("aux-bus"),
         R"(<rect x="3" y="8" width="13" height="12" rx="2"/><path d="M7 16v-3"/><path d="M11.5 16v-5"/><path d="M14 10l7-7"/><path d="M15.5 3H21v5.5"/>)"},
        {QStringLiteral("state"), R"(<path d="M5 21V4"/><path d="M5 4h12l-2.5 4L17 12H5"/>)"},
        {QStringLiteral("object"), R"(<rect x="5" y="5" width="14" height="14" rx="2.5"/>)"},
        {QStringLiteral("wem"), R"(<path d="M3 12h2l2-6 3 12 3-9 2 6 2-3h4"/>)"},
        {QStringLiteral("volume"),
         R"(<path d="M4 9.5h3.5L12 6v12l-4.5-3.5H4z"/><path d="M15.5 9.5a3.5 3.5 0 0 1 0 5"/><path d="M18 7a7 7 0 0 1 0 10"/>)"},
        {QStringLiteral("volume-off"),
         R"(<path d="M4 9.5h3.5L12 6v12l-4.5-3.5H4z"/><path d="M16 10l4 4"/><path d="M20 10l-4 4"/>)"},
        {QStringLiteral("pause"),
         R"(<rect x="6.5" y="5.5" width="3.5" height="13" rx="1" fill="%1"/><rect x="14" y="5.5" width="3.5" height="13" rx="1" fill="%1"/>)"},
    };
    return table;
}

QByteArray codicon_svg(const QString& file, const QColor& color) {
    QFile source(QStringLiteral(":/app/codicons/%1.svg").arg(file));
    if (!source.open(QIODevice::ReadOnly)) {
        qWarning("icons: no Codicon %s", qPrintable(file));
        return {};
    }
    const QByteArray fill = QStringLiteral(R"(fill="%1" opacity="%2")")
                                .arg(color.name(QColor::HexRgb), QString::number(color.alphaF()))
                                .toUtf8();
    return source.readAll().replace(QByteArrayLiteral("fill=\"currentColor\""), fill);
}

QByteArray stroke_svg(const char* shape, const QColor& color) {
    const QString color_name = color.name(QColor::HexRgb);
    const QString body = QString::fromUtf8(shape).replace(QLatin1StringView("%1"), color_name);
    return QStringLiteral(R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="%1" )"
                          R"(opacity="%2" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round">%3</svg>)")
        .arg(color_name, QString::number(color.alphaF()), body)
        .toUtf8();
}

// Where to draw a Codicon inside a square of `side` device pixels. Their
// lines sit on whole pixels of the 16 px grid and blur when scaled by a
// fraction: 16-23 px get them at 1:1 in the middle, 32 and 48 px at 2:1
// and 3:1, other sizes simply fill the square.
QRectF codicon_place(int side) {
    const bool on_grid = (side >= 16 && side < 24) || side == 32 || side == 48;
    if (!on_grid) {
        return QRectF(0, 0, side, side);
    }
    const int box = 16 * std::max(1, side / 16);
    const int offset = (side - box) / 2;
    return QRectF(offset, offset, box, box);
}

// The Codicon to draw: the mapped one, none for our own 24-grid shapes, and
// "info" for unknown names.
QString codicon_for(const QString& name) {
    if (const auto found = codicons().constFind(name); found != codicons().cend()) {
        return found.value();
    }
    return shapes().contains(name) ? QString() : QStringLiteral("info");
}

class SvgIconEngine : public QIconEngine {
public:
    explicit SvgIconEngine(const QString& name, const QColor& color = {}) : name_(name), color_(color) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        const qreal dpr = painter->device() != nullptr ? painter->device()->devicePixelRatioF() : 1.0;
        painter->drawPixmap(rect, render(rect.size(), dpr, mode, state));
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        return render(size, 1.0, mode, state);
    }

    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
        return render(size, scale, mode, state);
    }

    QIconEngine* clone() const override { return new SvgIconEngine(name_, color_); }

    QString key() const override { return QStringLiteral("wq-svg"); }

    bool isNull() override { return false; }

private:
    QColor color_for(QIcon::Mode mode) const {
        const QPalette palette = QApplication::palette();
        if (mode == QIcon::Disabled) {
            QColor color = palette.color(QPalette::Disabled, QPalette::ButtonText);
            color.setAlphaF(color.alphaF() * 0.45f);
            return color;
        }
        if (color_.isValid()) {
            return color_;
        }
        if (mode == QIcon::Selected) {
            return palette.color(QPalette::Active, QPalette::HighlightedText);
        }
        return palette.color(QPalette::Active, QPalette::ButtonText);
    }

    QPixmap render(const QSize& size, qreal dpr, QIcon::Mode mode, QIcon::State) const {
        const QColor color = color_for(mode);
        const QString cache_key = QStringLiteral("wq-icon:%1:%2:%3x%4@%5")
                                      .arg(name_, color.name(QColor::HexArgb))
                                      .arg(size.width())
                                      .arg(size.height())
                                      .arg(dpr);
        QPixmap pixmap;
        if (QPixmapCache::find(cache_key, &pixmap)) {
            return pixmap;
        }

        // Painted in device pixels, so Codicons land on whole pixels.
        const QSize device = (QSizeF(size) * dpr).toSize();
        pixmap = QPixmap(device);
        pixmap.fill(Qt::transparent);
        const int side = qMin(device.width(), device.height());
        const QPointF corner((device.width() - side) / 2, (device.height() - side) / 2);
        const QString codicon = codicon_for(name_);
        const QRectF target = codicon.isEmpty() ? QRectF(0, 0, side, side) : codicon_place(side);
        const QByteArray svg =
            codicon.isEmpty() ? stroke_svg(shapes().value(name_), color) : codicon_svg(codicon, color);

        QSvgRenderer renderer(svg);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        renderer.render(&painter, target.translated(corner));
        painter.end();
        pixmap.setDevicePixelRatio(dpr);

        QPixmapCache::insert(cache_key, pixmap);
        return pixmap;
    }

    QString name_;
    QColor color_;  // none: the text color of the palette
};
}  // namespace

QIcon get(const QString& name) {
    return QIcon(new SvgIconEngine(name));
}

QIcon get(const QString& name, const QColor& color) {
    return QIcon(new SvgIconEngine(name, color));
}
}  // namespace wq::gui::icons
