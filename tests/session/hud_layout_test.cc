// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/hud_layout.h"

#include <gtest/gtest.h>

namespace nightcap::session::hud {
namespace {

using config::OverlayPosition;

TEST(HudLayout, ARenderFailureIsRetriedWithABackoff) {
    RenderRetry retry;
    EXPECT_TRUE(retry.Allowed(0, 1.0F));
    retry.Failed(0, 1.0F);
    EXPECT_FALSE(retry.Allowed(kFirstRetryUs - 1, 1.0F));
    EXPECT_TRUE(retry.Allowed(kFirstRetryUs, 1.0F));
    EXPECT_TRUE(retry.Allowed(1, 2.0F));
    retry.Failed(kFirstRetryUs, 1.0F);
    EXPECT_FALSE(retry.Allowed(3 * kFirstRetryUs - 1, 1.0F));
    EXPECT_TRUE(retry.Allowed(3 * kFirstRetryUs, 1.0F));
    std::int64_t now = 3 * kFirstRetryUs;
    for (int i = 0; i < 20; ++i) {
        retry.Failed(now, 1.0F);
        now += kLongestRetryUs;
    }
    EXPECT_TRUE(retry.Allowed(now, 1.0F));
    retry.Failed(now, 1.0F);
    EXPECT_FALSE(retry.Allowed(now + kLongestRetryUs - 1, 1.0F));
    retry.Succeeded();
    EXPECT_TRUE(retry.Allowed(now, 1.0F));
    retry.Failed(now, 1.0F);
    EXPECT_TRUE(retry.Allowed(now + kFirstRetryUs, 1.0F));
}

TEST(HudLayout, PlacesTheHudAtEachPosition) {
    const Size bubble{100, 44};
    EXPECT_EQ(PlaceBubble(OverlayPosition::kBottomLeft, 1000, 600, bubble, 64, 24), (Rect{24, 532, 100, 44}));
    EXPECT_EQ(PlaceBubble(OverlayPosition::kBottomCenter, 1000, 600, bubble, 64, 24), (Rect{450, 532, 100, 44}));
    EXPECT_EQ(PlaceBubble(OverlayPosition::kBottomRight, 1000, 600, bubble, 64, 24), (Rect{876, 532, 100, 44}));
    EXPECT_EQ(PlaceBubble(OverlayPosition::kTopRight, 1000, 600, bubble, 64, 24), (Rect{876, 64, 100, 44}));
    EXPECT_EQ(PlaceBubble(OverlayPosition::kTopCenter, 1000, 600, bubble, 64, 24), (Rect{450, 64, 100, 44}));
}

TEST(HudLayout, KeepsTheHudInsideASmallWindow) {
    EXPECT_EQ(PlaceBubble(OverlayPosition::kBottomRight, 80, 30, {100, 44}, 64, 24), (Rect{0, 0, 100, 44}));
    EXPECT_EQ(PlaceBubble(OverlayPosition::kTopRight, 120, 100, {100, 44}, 64, 24), (Rect{0, 56, 100, 44}));
}

TEST(HudLayout, CentersThePopupAndATopCenterHudAsOneRow) {
    const Placement row = LayOut(OverlayPosition::kTopCenter, 1000, 600, {200, 44}, {120, 44}, 1.0F);
    EXPECT_EQ(row.popup, (Rect{336, 12, 200, 44}));
    EXPECT_EQ(row.hud, (Rect{544, 12, 120, 44}));
    const Placement alone = LayOut(OverlayPosition::kTopCenter, 1000, 600, {}, {120, 44}, 1.0F);
    EXPECT_EQ(alone.hud, (Rect{440, 12, 120, 44}));
    EXPECT_TRUE(alone.popup.empty());
}

TEST(HudLayout, SlidesTheHudBackToTheCenterAsThePopupLeaves) {
    const Placement half = LayOut(OverlayPosition::kTopCenter, 1000, 600, {200, 44}, {120, 44}, 1.0F, 0.5);
    EXPECT_EQ(half.hud.x, 492);
    EXPECT_EQ(half.popup.x, 284);
    const Placement gone = LayOut(OverlayPosition::kTopCenter, 1000, 600, {200, 44}, {120, 44}, 1.0F, 0.0);
    EXPECT_EQ(gone.hud.x, 440);
}

TEST(HudLayout, LowersThePopupRowByTheLocationOffset) {
    const Placement placed = LayOut(OverlayPosition::kTopRight, 2000, 1200, {400, 88}, {240, 88}, 2.0F, 1.0, 40);
    EXPECT_EQ(placed.popup.y, 80);
    EXPECT_EQ(placed.hud.y, 128);
}

TEST(HudLayout, PutsATopRightHudBelowTheTopBarButtons) {
    const Placement placed = LayOut(OverlayPosition::kTopRight, 1000, 600, {}, {120, 44}, 1.0F);
    EXPECT_EQ(placed.hud, (Rect{856, 64, 120, 44}));
}

TEST(HudLayout, LaysOutEachBubbleOnItsOwnAtAnySize) {
    const Placement placed = LayOut(OverlayPosition::kBottomRight, 7680, 4320, {800, 176}, {712, 176}, 4.0F);
    EXPECT_EQ(placed.popup, (Rect{3440, 48, 800, 176}));
    EXPECT_EQ(placed.hud, (Rect{6872, 4048, 712, 176}));
}

TEST(HudLayout, LaysOutOnlyWhatIsShown) {
    const Placement none = LayOut(OverlayPosition::kBottomLeft, 1000, 600, {}, {}, 1.0F);
    EXPECT_TRUE(none.popup.empty());
    EXPECT_TRUE(none.hud.empty());
    const Placement popup = LayOut(OverlayPosition::kBottomLeft, 1000, 600, {200, 44}, {}, 1.0F);
    EXPECT_EQ(popup.popup, (Rect{400, 12, 200, 44}));
    EXPECT_TRUE(popup.hud.empty());
}

TEST(HudLayout, FadesOverTheFadeTime) {
    EXPECT_DOUBLE_EQ(StepFade(0.0, true, 100'000, 200'000), 0.5);
    EXPECT_DOUBLE_EQ(StepFade(0.5, true, 200'000, 200'000), 1.0);
    EXPECT_DOUBLE_EQ(StepFade(0.5, false, 50'000, 200'000), 0.25);
    EXPECT_DOUBLE_EQ(StepFade(0.1, false, 200'000, 200'000), 0.0);
    EXPECT_DOUBLE_EQ(StepFade(0.3, true, -5, 200'000), 0.3);
    EXPECT_DOUBLE_EQ(StepFade(0.3, true, 1, 0), 1.0);
    EXPECT_DOUBLE_EQ(Smoothstep(0.5), 0.5);
    EXPECT_DOUBLE_EQ(Smoothstep(2.0), 1.0);
}

TEST(HudLayout, FollowsFractionalScalingInQuarterSteps) {
    EXPECT_FLOAT_EQ(QuantizeScale(1.3F), 1.25F);
    EXPECT_FLOAT_EQ(QuantizeScale(1.4F), 1.5F);
    EXPECT_FLOAT_EQ(QuantizeScale(0.0F), 1.0F);
    EXPECT_FLOAT_EQ(QuantizeScale(2.0F), 2.0F);
    EXPECT_EQ(BubbleHeight(1.5F), 66U);
}

TEST(HudLayout, SizesTheBubblesFromTheirText) {
    EXPECT_EQ(PopupWidth(100.0F, 1.0F), 158U);
    EXPECT_EQ(PopupWidth(100.0F, 2.0F), 216U);
    EXPECT_FLOAT_EQ(PopupTextRoom(1920, 1.0F), 1814.0F);
    EXPECT_EQ(HudWidth(true, 60.0F, true, 50.0F, 1.0F).width, 178U);
    EXPECT_EQ(HudWidth(true, 60.0F, false, 50.0F, 1.0F).width, 92U);
    EXPECT_EQ(HudWidth(false, 60.0F, true, 50.0F, 1.0F).width, 102U);
    EXPECT_EQ(HudWidth(false, 60.0F, false, 50.0F, 1.0F).width, 0U);
}

}
}
