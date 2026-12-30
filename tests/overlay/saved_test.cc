// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/saved.h"

#include <gtest/gtest.h>

#include "support/scratch.h"

namespace nightcap::overlay {
namespace {

TEST(Saved, KeepsPlacesAndLooksAndSkipsWhatItCannotUse) {
    const test_support::ScratchDir scratch;
    const std::filesystem::path file = scratch.path() / "state/overlay.json";
    const Result<Saved> missing = Load(file);
    ASSERT_TRUE(missing);
    EXPECT_EQ(*missing, Saved{});

    Saved saved;
    saved.spots[1] = Spot{Edge::kFar, 24.5F, Edge::kMiddle, -3.0F, "bottom_left"};
    saved.styles[0] = {.size = 1.5F, .opacity = 0.25F};
    saved.parts[1] = 2;
    std::filesystem::create_directories(file.parent_path());
    ASSERT_TRUE(Save(file, saved));
    const Result<Saved> read = Load(file);
    ASSERT_TRUE(read);
    EXPECT_EQ(*read, saved);

    test_support::WriteFile(file, R"({"stats":{"x_edge":"sideways","x":1,"y_edge":"far","y":2,"base":"","size":90,
                                      "opacity":"clear","parts":-3},"location":4,"later":7})");
    const Result<Saved> odd = Load(file);
    ASSERT_TRUE(odd);
    EXPECT_EQ(odd->spots, Spots{});
    EXPECT_EQ(odd->styles[0], Style{});
    EXPECT_EQ(odd->parts[1], 0U);
    EXPECT_EQ(odd->styles[1], (Style{.size = kLargestSize}));
    test_support::WriteFile(file, "[1,");
    EXPECT_FALSE(Load(file));
}

TEST(Saved, ReadsAFileFromBeforeItemsHadLooks) {
    const test_support::ScratchDir scratch;
    const std::filesystem::path file = scratch.path() / "overlay.json";
    test_support::WriteFile(file,
                            R"({"stats":{"x_edge":"near","x":30.0,"y_edge":"far","y":12.0,"base":"bottom_left"}})");
    const Result<Saved> read = Load(file);
    ASSERT_TRUE(read);
    EXPECT_EQ(read->spots[1], (Spot{Edge::kNear, 30.0F, Edge::kFar, 12.0F, "bottom_left"}));
    EXPECT_EQ(read->styles[1], Style{});
}

}
}
