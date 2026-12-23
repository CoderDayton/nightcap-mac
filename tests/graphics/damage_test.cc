// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/damage.h"

#include <gtest/gtest.h>

namespace nightcap::graphics {
namespace {

TEST(Damage, KeepsPiecesApartAndDropsCoveredOnes) {
    Damage damage;
    damage.Add({5, 5, 5, 9});
    EXPECT_TRUE(damage.empty());
    damage.Add({0, 0, 10, 10});
    damage.Add({2, 2, 4, 4});
    damage.Add({50, 50, 60, 60});
    EXPECT_EQ(damage.boxes(), (std::vector<Box>{{0, 0, 10, 10}, {50, 50, 60, 60}}));
    damage.Add({0, 0, 100, 100});
    EXPECT_EQ(damage.boxes(), (std::vector<Box>{{0, 0, 100, 100}}));
}

TEST(Damage, BecomesItsBoundingBoxPastTheMostPieces) {
    Damage damage;
    for (int i = 0; i <= static_cast<int>(Damage::kMost); ++i) damage.Add({i * 10, i, i * 10 + 5, i + 1});
    EXPECT_EQ(damage.boxes(), (std::vector<Box>{{0, 0, 165, 17}}));
}

}  // namespace
}  // namespace nightcap::graphics
