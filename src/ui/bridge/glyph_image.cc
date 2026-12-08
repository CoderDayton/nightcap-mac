// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/glyph_image.h"

#include <QHash>
#include <QImageReader>
#include <QPainter>
#include <QQuickWindow>

#include <cmath>

namespace nightcap::ui {
namespace {

QImage Mask(const QString& name, int pixels) {
    static QHash<QString, QImage> masks;
    const QString key = name + QLatin1Char('@') + QString::number(pixels);
    if (const auto found = masks.constFind(key); found != masks.constEnd()) return *found;
    QImageReader reader(QStringLiteral(":/qt/qml/Nightcap/icons/%1.svg").arg(name));
    reader.setScaledSize(QSize(pixels, pixels));
    const QImage mask = reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    masks.insert(key, mask);
    return mask;
}

}

GlyphImage::GlyphImage(QQuickItem* parent) : QQuickPaintedItem(parent) { setAntialiasing(true); }

void GlyphImage::setName(const QString& name) {
    if (name_ == name) return;
    name_ = name;
    drawn_pixels_ = 0;
    emit nameChanged();
    update();
}

void GlyphImage::setColor(const QColor& color) {
    if (color_ == color) return;
    color_ = color;
    drawn_pixels_ = 0;
    emit colorChanged();
    update();
}

QImage GlyphImage::Tinted(const QString& name, int pixels, const QColor& color) {
    if (name.isEmpty() || pixels <= 0) return QImage();
    QImage image = Mask(name, pixels);
    if (image.isNull()) return image;
    QPainter painter(&image);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(image.rect(), color);
    return image;
}

void GlyphImage::paint(QPainter* painter) {
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    const int pixels = static_cast<int>(std::ceil(std::min(width(), height()) * ratio));
    if (pixels != drawn_pixels_) {
        drawn_ = Tinted(name_, pixels, color_);
        drawn_pixels_ = pixels;
    }
    if (drawn_.isNull()) return;
    const qreal side = std::min(width(), height());
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawImage(QRectF((width() - side) / 2, (height() - side) / 2, side, side), drawn_);
}

}
