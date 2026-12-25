// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/motion_budget.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace nightcap::upscale {
namespace {

constexpr double kFrame = 1e9 / 60.0;
constexpr MotionBudget::Limits kLimits = MotionBudget::kGpuTriangles;

// A crowd of `wanted` triangles on a GPU that takes `cost` ns for each.
std::uint32_t Settle(MotionBudget& budget, std::uint32_t wanted, double cost, double frame = kFrame) {
    std::uint32_t drawn = 0;
    for (int i = 0; i < 200; ++i) {
        drawn = std::min(wanted, budget.count());
        budget.Learn(drawn * cost, frame, drawn, drawn < wanted);
    }
    return drawn;
}

TEST(MotionBudget, AFastGpuDrawsTheWholeCrowd) {
    MotionBudget budget(kLimits);
    EXPECT_EQ(Settle(budget, 1'200'000, 0.2), 1'200'000U);
}

TEST(MotionBudget, ASlowGpuStaysWithinItsShare) {
    MotionBudget budget(kLimits);
    EXPECT_NEAR(Settle(budget, 1'200'000, 5.0) * 5.0, kFrame * kLimits.share, kFrame * 0.001);
}

TEST(MotionBudget, GrowsAgainWhenFramesGetLonger) {
    MotionBudget budget(kLimits);
    const std::uint32_t fast = Settle(budget, 1'200'000, 2.0, kFrame / 4);
    EXPECT_GT(Settle(budget, 1'200'000, 2.0), fast * 3);
}

TEST(MotionBudget, ASmallCrowdSaysNothingAboutABiggerOne) {
    MotionBudget budget(kLimits);
    Settle(budget, 1'000, 0.2);
    EXPECT_EQ(budget.count(), kLimits.start);
}

TEST(MotionBudget, KeepsTheNearestHoweverSlow) {
    MotionBudget budget(kLimits);
    EXPECT_EQ(Settle(budget, 1'200'000, 1000.0), kLimits.least);
}

TEST(MotionBudget, IgnoresFramesItCannotRead) {
    MotionBudget budget(kLimits);
    budget.Learn(0.0, kFrame, 1000, true);
    budget.Learn(1e9, 0.0, 1000, true);
    budget.Learn(1e9, kFrame, 0, true);
    EXPECT_EQ(budget.count(), kLimits.start);
}

}  // namespace
}  // namespace nightcap::upscale
