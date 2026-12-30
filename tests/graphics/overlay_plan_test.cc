// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <memory>

#include "nightcap/graphics/overlay_source.h"

namespace nightcap::graphics {
namespace {

constexpr std::uint32_t kUnorm = 37;
constexpr std::uint32_t kSrgb = 43;

OverlayBitmap Bitmap(std::uint64_t id, std::uint32_t width, std::uint32_t height) {
    OverlayBitmap bitmap;
    bitmap.id = id;
    bitmap.width = width;
    bitmap.height = height;
    bitmap.rgba.assign(std::size_t{width} * height * 4, 0);
    return bitmap;
}

TEST(OverlayPlan, MakesATextureForANewLayer) {
    EXPECT_EQ(PlanLayer({}, Bitmap(1, 178, 44), kUnorm), LayerAction::kRecreate);
}

TEST(OverlayPlan, KeepsALayerWhosePixelsDidNotChange) {
    const LayerTexture have{7, 192, 64, kUnorm};
    EXPECT_EQ(PlanLayer(have, Bitmap(7, 178, 44), kUnorm), LayerAction::kKeep);
}

TEST(OverlayPlan, UploadsOnlyChangedPixelsIntoAFittingTexture) {
    const LayerTexture have{7, 192, 64, kUnorm};
    EXPECT_EQ(PlanLayer(have, Bitmap(8, 180, 44), kUnorm), LayerAction::kUpload);
    EXPECT_EQ(PlanLayer(have, Bitmap(0, 180, 44), kUnorm), LayerAction::kUpload);
}

TEST(OverlayPlan, RecreatesATextureThatIsTooSmallOrInTheWrongFormat) {
    const LayerTexture have{7, 192, 64, kUnorm};
    EXPECT_EQ(PlanLayer(have, Bitmap(8, 200, 44), kUnorm), LayerAction::kRecreate);
    EXPECT_EQ(PlanLayer(have, Bitmap(8, 100, 88), kUnorm), LayerAction::kRecreate);
    EXPECT_EQ(PlanLayer(have, Bitmap(7, 178, 44), kSrgb), LayerAction::kRecreate);
}

TEST(OverlayPlan, GrowsTexturesInSteps) {
    EXPECT_EQ(GrownExtent(178, 44).width, 192U);
    EXPECT_EQ(GrownExtent(178, 44).height, 64U);
    EXPECT_EQ(GrownExtent(1, 1).width, 64U);
    EXPECT_EQ(GrownExtent(129, 128).width, 192U);
    EXPECT_EQ(GrownExtent(129, 128).height, 128U);
}

TEST(OverlayPlan, AFadeChangesNoPixels) {
    auto bitmap = std::make_shared<const OverlayBitmap>(Bitmap(3, 178, 44));
    LayerTexture have{0, 0, 0, kUnorm};
    ASSERT_EQ(PlanLayer(have, *bitmap, kUnorm), LayerAction::kRecreate);
    have = {bitmap->id, GrownExtent(178, 44).width, GrownExtent(178, 44).height, kUnorm};
    for (float opacity = 1.0F; opacity > 0.0F; opacity -= 0.1F) {
        const OverlayLayer layer{bitmap, 10, 10, opacity};
        EXPECT_EQ(PlanLayer(have, *layer.bitmap, kUnorm), LayerAction::kKeep);
    }
}

TEST(OverlayPlan, ClipsALayerToTheView) {
    auto bitmap = std::make_shared<const OverlayBitmap>(Bitmap(1, 100, 44));
    const auto inside = ClipLayer({bitmap, 10, 20, 1.0F}, 1920, 1080);
    ASSERT_TRUE(inside);
    EXPECT_EQ(inside->left, 10);
    EXPECT_EQ(inside->width, 100U);
    const auto partly = ClipLayer({bitmap, -40, 1060, 1.0F}, 1920, 1080);
    ASSERT_TRUE(partly);
    EXPECT_EQ(partly->left, 0);
    EXPECT_EQ(partly->width, 60U);
    EXPECT_EQ(partly->height, 20U);
    const auto stretched = ClipLayer({bitmap, 100, 0, 1.0F, 5000, 2}, 1920, 1080);
    ASSERT_TRUE(stretched);
    EXPECT_EQ(stretched->width, 1820U);
    EXPECT_EQ(stretched->height, 2U);
    EXPECT_FALSE(ClipLayer({bitmap, 1920, 0, 1.0F}, 1920, 1080));
    EXPECT_FALSE(ClipLayer({bitmap, 0, 0, 0.0F}, 1920, 1080));
    EXPECT_FALSE(ClipLayer({nullptr, 0, 0, 1.0F}, 1920, 1080));
    auto short_pixels = std::make_shared<OverlayBitmap>(Bitmap(1, 100, 44));
    short_pixels->rgba.resize(10);
    EXPECT_FALSE(ClipLayer({short_pixels, 0, 0, 1.0F}, 1920, 1080));
}

TEST(OverlayPlan, DrawsAPieceOfALayerWhereItGoes) {
    auto bitmap = std::make_shared<const OverlayBitmap>(Bitmap(1, 100, 80));
    OverlayLayer layer{bitmap, 10, 20, 0.5F, 100, 40};
    layer.pieces = std::make_shared<const std::vector<OverlayPiece>>(
        std::vector<OverlayPiece>{{0, 0, 100, 40, 0, 0, 1.0F}, {30, 40, 20, 40, 90, 0, 0.5F}});
    ASSERT_EQ(DrawCount(layer), 2U);
    const auto clip = ClipLayer(layer, 1920, 1080);
    ASSERT_TRUE(clip);
    const auto draw = DrawAt(layer, *clip, 1);
    ASSERT_TRUE(draw);
    EXPECT_EQ(draw->clip.left, 100);
    EXPECT_EQ(draw->clip.width, 10U);
    EXPECT_EQ(draw->clip.left - draw->origin_x, 30);
    EXPECT_EQ(draw->clip.top - draw->origin_y, 40);
    EXPECT_FLOAT_EQ(draw->opacity, 0.25F);
    layer.pieces = std::make_shared<const std::vector<OverlayPiece>>();
    EXPECT_FALSE(ClipLayer(layer, 1920, 1080));
}

}
}
