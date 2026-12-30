// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/snap.h"

#include <gtest/gtest.h>

#include <array>

namespace nightcap::overlay {
namespace {

// A 100 pixel item in a 1000 pixel view.
Snapped At(std::int32_t at, std::span<const Neighbour> others = {}) { return Snap(at, 100, 1000, 1.0F, false, others); }

TEST(Snap, TakesTheClosestLineOfAnotherItem) {
    const std::array others = {Neighbour{600, 160, false}};
    EXPECT_EQ(At(593, others), (Snapped{600, 600}));
    EXPECT_EQ(At(663, others), (Snapped{660, 760})) << "far edges";
    EXPECT_EQ(At(634, others), (Snapped{630, 680})) << "middles";
    EXPECT_EQ(At(615, others), (Snapped{615, std::nullopt}));
}

TEST(Snap, SitsBesideAnItemOnlyWhenLevelWithIt) {
    EXPECT_EQ(At(765, std::array{Neighbour{600, 160, true}}).at, 768);
    EXPECT_EQ(At(495, std::array{Neighbour{600, 160, true}}).at, 492);
    EXPECT_EQ(At(765, std::array{Neighbour{600, 160, false}}).at, 765);
}

TEST(Snap, NeverLeavesTheViewForAnotherItem) {
    EXPECT_EQ(At(895, std::array{Neighbour{903, 40, false}}).at, 895);
    EXPECT_EQ(At(-50).at, 0);
}

}
}
