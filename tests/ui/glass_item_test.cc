// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QImage>
#include <QPainter>
#include <QQuickItem>
#include <QQuickWindow>

#include <gtest/gtest.h>

#include "bridge/glass_item.h"

namespace nightcap::ui::testing {
namespace {

// Red left of x = width / 2, blue from it.
QImage Halves(int width, int height) {
    QImage frost(width, height, QImage::Format_ARGB32_Premultiplied);
    frost.fill(QColor(200, 40, 40));
    for (int y = 0; y < height; ++y) {
        for (int x = width / 2; x < width; ++x) frost.setPixel(x, y, qRgb(40, 40, 200));
    }
    return frost;
}

QImage Paint(QSize device, qreal ratio, const GlassLayer& layer) {
    QImage canvas(device, QImage::Format_ARGB32_Premultiplied);
    canvas.setDevicePixelRatio(ratio);
    canvas.fill(Qt::transparent);
    QPainter painter(&canvas);
    PaintGlass(painter, QSizeF(device) / ratio, layer);
    painter.end();
    return canvas;
}

TEST(GlassPaint, ACardShowsThePatchOfFrostBehindIt) {
    const QImage frost = Halves(200, 100);
    GlassLayer layer;
    layer.frost = &frost;
    layer.at = QPointF(90, 10);
    const QImage out = Paint(QSize(40, 30), 1, layer);
    EXPECT_EQ(out.pixelColor(5, 15), QColor(200, 40, 40));
    EXPECT_EQ(out.pixelColor(15, 15), QColor(40, 40, 200));
}

TEST(GlassPaint, OnAHighDensityScreenThePatchStillLinesUp) {
    const QImage frost = Halves(400, 200);
    GlassLayer layer;
    layer.frost = &frost;
    // 95 logical pixels are 190 device ones, 10 short of the split at 200.
    layer.at = QPointF(95, 0);
    layer.ratio = 2;
    const QImage out = Paint(QSize(80, 60), 2, layer);
    EXPECT_EQ(out.pixelColor(5, 30), QColor(200, 40, 40));
    EXPECT_EQ(out.pixelColor(15, 30), QColor(40, 40, 200));
}

TEST(GlassPaint, TintCoversTheFrostByItsStrength) {
    const QImage frost = Halves(200, 100);
    GlassLayer layer;
    layer.frost = &frost;
    layer.tint = QColor(0, 255, 0);
    EXPECT_EQ(Paint(QSize(40, 30), 1, layer).pixelColor(20, 15), QColor(0, 255, 0));
    layer.tint.setAlphaF(0.5F);
    const QColor half = Paint(QSize(40, 30), 1, layer).pixelColor(20, 15);
    EXPECT_NEAR(half.green(), 148, 3);
    EXPECT_NEAR(half.red(), 100, 3);
}

// Without frost, an animation's glass is the tint over whatever lies beneath.
TEST(GlassPaint, WithoutFrostOnlyTheTintIsDrawn) {
    GlassLayer layer;
    layer.tint = QColor(0, 255, 0, 128);
    const QColor middle = Paint(QSize(40, 30), 1, layer).pixelColor(20, 15);
    EXPECT_NEAR(middle.alpha(), 128, 1);
}

TEST(GlassPaint, EdgeLightBrightensTheTopAndRoundingClearsTheCorners) {
    QImage grey(200, 100, QImage::Format_ARGB32_Premultiplied);
    grey.fill(QColor(90, 90, 90));
    GlassLayer layer;
    layer.frost = &grey;
    layer.edge = 1;
    layer.radius = 10;
    const QImage out = Paint(QSize(80, 60), 1, layer);
    EXPECT_GT(out.pixelColor(40, 2).lightness(), out.pixelColor(40, 40).lightness() + 10);
    EXPECT_EQ(out.pixelColor(0, 0).alpha(), 0);
    layer.edge = 0;
    const QImage plain = Paint(QSize(80, 60), 1, layer);
    EXPECT_EQ(plain.pixelColor(40, 2), plain.pixelColor(40, 40));
}

// A card scrolled out of its page must not draw over the dock below it.
TEST(GlassItemWindow, AGlassOutsideItsClipDrawsNothing) {
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    {
        QQuickWindow window;
        window.setColor(Qt::black);
        window.resize(100, 100);
        auto* page = new QQuickItem(window.contentItem());
        page->setClip(true);
        page->setSize(QSizeF(100, 50));
        auto* glass = new GlassItem(page);
        glass->setPosition(QPointF(0, 60));
        glass->setSize(QSizeF(100, 30));
        glass->setTint(Qt::red);
        window.show();
        const QImage shot = window.grabWindow();
        EXPECT_NE(shot.pixelColor(50, 75), QColor(Qt::red));
        glass->setY(10);
        EXPECT_EQ(window.grabWindow().pixelColor(50, 25), QColor(Qt::red));
    }
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Unknown);
}

}
}
