// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/spot.h"

#include <gtest/gtest.h>

#include "support/scratch.h"

namespace nightcap::overlay {
namespace {

constexpr Size kItem{100, 40};

TEST(Spot, GoesBackToWhereItWasDropped) {
    const Size view{1920, 1080};
    for (const Rect at :
         {Rect{0, 0, 100, 40}, Rect{910, 520, 100, 40}, Rect{1820, 1040, 100, 40}, Rect{37, 611, 100, 40}}) {
        EXPECT_EQ(PlaceAt(SpotOf(at, view, 1.0F), kItem, view, 1.0F), at) << at.x << "," << at.y;
    }
}

TEST(Spot, KeepsItsDistanceFromTheClosestEdge) {
    const Spot corner = SpotOf({1796, 1016, 100, 40}, {1920, 1080}, 1.0F);
    EXPECT_EQ(PlaceAt(corner, kItem, {1280, 720}, 1.0F), (Rect{1156, 656, 100, 40}));
    EXPECT_EQ(PlaceAt(corner, {200, 80}, {3840, 2160}, 2.0F), (Rect{3592, 2032, 200, 80}));
    const Spot middle = SpotOf({910, 24, 100, 40}, {1920, 1080}, 1.0F);
    EXPECT_EQ(PlaceAt(middle, {60, 40}, {1280, 720}, 1.0F), (Rect{610, 24, 60, 40}));
}

TEST(Spot, StaysInsideASmallerView) {
    const Spot spot = SpotOf({500, 300, 100, 40}, {1920, 1080}, 1.0F);
    EXPECT_EQ(PlaceAt(spot, kItem, {320, 200}, 1.0F).x, 220);
    EXPECT_EQ(PlaceAt(spot, {400, 40}, {320, 200}, 1.0F).x, 0);
}

TEST(SpotFile, KeepsSpotsAndSkipsWhatItCannotUse) {
    const test_support::ScratchDir scratch;
    const std::filesystem::path file = scratch.path() / "state/overlay.json";
    const Result<Spots> missing = LoadSpots(file);
    ASSERT_TRUE(missing);
    EXPECT_EQ(*missing, Spots{});

    Spots spots;
    spots[1] = Spot{Edge::kFar, 24.5F, Edge::kMiddle, -3.0F, "bottom_left"};
    std::filesystem::create_directories(file.parent_path());
    ASSERT_TRUE(SaveSpots(file, spots));
    const Result<Spots> read = LoadSpots(file);
    ASSERT_TRUE(read);
    EXPECT_EQ(*read, spots);

    test_support::WriteFile(file, R"({"stats":{"x_edge":"sideways","x":1,"y_edge":"far","y":2,"base":""},"later":7})");
    const Result<Spots> odd = LoadSpots(file);
    ASSERT_TRUE(odd);
    EXPECT_EQ(*odd, Spots{});
    test_support::WriteFile(file, "[1,");
    EXPECT_FALSE(LoadSpots(file));
}

}
}
