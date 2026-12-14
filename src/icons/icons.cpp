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

#include <QFile>
#include <QGuiApplication>
#include <QIconEngine>
#include <QImage>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPixmapCache>

#include <algorithm>

namespace wq::icons {
namespace {
// The folders of resources/icons, ascending: 16, 24, 32, 48, 64 for most
// icons (1x, 1.5x, 2x, 3x, 4x), 12/18/24 for the small ones, 20/30/40 for play.
constexpr int kPixelSizes[] = {12, 16, 18, 20, 24, 30, 32, 40, 48, 64};

QString path_of(const QString& name, int pixels) {
    return QStringLiteral(":/icons/%1/%2.png").arg(pixels).arg(name);
}

// A stored image and whether it has to be scaled to the square.
struct Source {
    QImage image;
    bool scaled = false;
};

// The image for a square of `side` device pixels: the exact size; else the
// largest smaller one, drawn 1:1 in the middle, while it fills 3/4 of the
// square; else the nearest larger one, scaled down.
Source pick(const QString& name, int side) {
    int smaller = 0;
    int larger = 0;
    for (const int pixels : kPixelSizes) {
        if (!QFile::exists(path_of(name, pixels))) {
            continue;
        }
        if (pixels <= side) {
            smaller = pixels;
        } else if (larger == 0) {
            larger = pixels;
        }
    }
    if (smaller != 0 && (smaller == side || 4 * smaller >= 3 * side || larger == 0)) {
        return {QImage(path_of(name, smaller)), false};
    }
    if (larger != 0) {
        return {QImage(path_of(name, larger)), true};
    }
    return {};
}

QImage tinted(const QImage& mask, const QColor& color) {
    QImage image = mask.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&image);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(image.rect(), color);
    return image;
}

class PngIconEngine : public QIconEngine {
public:
    explicit PngIconEngine(const QString& name, const QColor& color = {}) : name_(name), color_(color) {}

    PngIconEngine(const QString& name, QColor (*color)()) : name_(name), dynamic_color_(color) {}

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

    QIconEngine* clone() const override { return new PngIconEngine(*this); }

    QString key() const override { return QStringLiteral("wq-png"); }

    bool isNull() override { return false; }

private:
    QColor color_for(QIcon::Mode mode) const {
        const QPalette palette = QGuiApplication::palette();
        if (mode == QIcon::Disabled) {
            QColor color = palette.color(QPalette::Disabled, QPalette::ButtonText);
            if (palette.color(QPalette::Window).lightnessF() < 0.5) {
                color.setAlphaF(color.alphaF() * 0.45f);
            }
            return color;
        }
        if (dynamic_color_) {
            return dynamic_color_();
        }
        if (color_.isValid()) {
            return color_;
        }
        if (mode == QIcon::Selected) {
            return palette.color(QPalette::Active, QPalette::HighlightedText);
        }
        return palette.color(QPalette::Active, QPalette::ButtonText);
    }

    // Unknown names get "info", so a missing file shows instead of a gap.
    Source source(int side) const {
        Source found = pick(name_, side);
        if (found.image.isNull()) {
            qWarning("icons: no %s.png", qPrintable(name_));
            found = pick(QStringLiteral("info"), side);
        }
        return found;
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

        // Placed in device pixels, so the image lands on whole pixels.
        const QSize device = (QSizeF(size) * dpr).toSize();
        const int side = std::min(device.width(), device.height());
        const Source found = source(side);
        pixmap = QPixmap(device);
        pixmap.fill(Qt::transparent);
        if (!found.image.isNull()) {
            const QImage image = tinted(found.image, color);
            const QSize placed = found.scaled ? QSize(side, side) : image.size();
            const QRect target(QPoint((device.width() - placed.width()) / 2, (device.height() - placed.height()) / 2),
                               placed);
            QPainter painter(&pixmap);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, found.scaled);
            painter.drawImage(target, image);
        }
        pixmap.setDevicePixelRatio(dpr);

        QPixmapCache::insert(cache_key, pixmap);
        return pixmap;
    }

    QString name_;
    QColor (*dynamic_color_)() = nullptr;
    QColor color_;  // none: the text color of the palette
};
}  // namespace

QIcon get(const QString& name) {
    return QIcon(new PngIconEngine(name));
}

QIcon get(const QString& name, QColor (*color)()) {
    return QIcon(new PngIconEngine(name, color));
}

QIcon get(const QString& name, const QColor& color) {
    return QIcon(new PngIconEngine(name, color));
}
}  // namespace wq::icons
