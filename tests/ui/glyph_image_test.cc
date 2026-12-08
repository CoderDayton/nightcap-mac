// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QColor>
#include <QImage>

#include <gtest/gtest.h>

#include "bridge/glyph_image.h"
#include "bridge/value_convert.h"
#include "nightcap/settings/layout.h"

namespace nightcap::ui {
namespace {

int Painted(const QImage& image, const QColor& wanted) {
    int painted = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor pixel = image.pixelColor(x, y);
            if (pixel.alpha() < 128) continue;
            ++painted;
            EXPECT_NEAR(pixel.red(), wanted.red(), 3) << x << "," << y;
            EXPECT_NEAR(pixel.green(), wanted.green(), 3) << x << "," << y;
            EXPECT_NEAR(pixel.blue(), wanted.blue(), 3) << x << "," << y;
        }
    }
    return painted;
}

TEST(GlyphImageTest, EveryPaintedPixelTakesTheAskedColour) {
    const QColor light(252, 252, 252);
    const QImage outline = GlyphImage::Tinted(QStringLiteral("search"), 32, light);
    ASSERT_EQ(outline.size(), QSize(32, 32));
    EXPECT_GT(Painted(outline, light), 20);

    const QColor accent(61, 174, 233);
    const QImage filled = GlyphImage::Tinted(QStringLiteral("discord"), 32, accent);
    ASSERT_EQ(filled.size(), QSize(32, 32));
    EXPECT_GT(Painted(filled, accent), 200);
}

TEST(GlyphImageTest, EveryPageIconIsShipped) {
    for (const settings::Page& page : settings::Layout()) {
        EXPECT_FALSE(GlyphImage::Tinted(ToQString(page.icon), 16, Qt::white).isNull()) << page.icon;
    }
    EXPECT_TRUE(GlyphImage::Tinted(QStringLiteral("no-such-icon"), 16, Qt::white).isNull());
    EXPECT_TRUE(GlyphImage::Tinted(QString(), 16, Qt::white).isNull());
}

}
}
