// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/border.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace nightcap::overlay {
namespace {

constexpr Rect kPill{100, 50, 120, 44};

TEST(Border, PopsOutPastItsThicknessAndSettles) {
    Border border;
    EXPECT_EQ(border.Around(kPill, 22.0F, 1.0F).bitmap, nullptr);
    border.Set(true, true);
    std::uint32_t widest = 0;
    int steps = 0;
    for (bool moving = true; moving; ++steps) {
        moving = border.Step(0.016F);
        if (const auto layer = border.Around(kPill, 22.0F, 1.0F); layer.bitmap) {
            widest = std::max(widest, layer.bitmap->width);
        }
    }
    EXPECT_LE(steps, 13);
    EXPECT_GT(widest, 128U);
    EXPECT_EQ(border.Around(kPill, 22.0F, 1.0F).bitmap->width, 128U);
    border.Set(false, false);
    while (border.Step(0.016F)) {
    }
    EXPECT_EQ(border.Around(kPill, 22.0F, 1.0F).bitmap, nullptr);
}

TEST(Border, FollowsTheRoundedShapeThreePixelsThick) {
    Border border;
    border.Set(true, true);
    while (border.Step(1.0F)) {
    }
    const graphics::OverlayLayer layer = border.Around(kPill, 22.0F, 1.0F);
    ASSERT_TRUE(graphics::UsableBitmap(layer.bitmap.get()));
    EXPECT_EQ(layer.x, 96);
    const auto alpha = [&](std::uint32_t x, std::uint32_t y) {
        return layer.bitmap->rgba[(std::size_t{y} * layer.bitmap->width + x) * 4 + 3];
    };
    EXPECT_EQ(alpha(64, 0), 0);
    for (std::uint32_t y = 1; y <= 3; ++y) EXPECT_EQ(alpha(64, y), 255) << y;
    EXPECT_EQ(alpha(64, 4), 0);
    EXPECT_EQ(alpha(64, 26), 0) << "the overlay itself stays clear";
    EXPECT_EQ(alpha(4, 4), 0) << "no square corner";
    EXPECT_EQ(border.Around(kPill, 22.0F, 1.0F).bitmap, layer.bitmap);
}

}
}
