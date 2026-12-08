// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "thumbnail_flags.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>

namespace nightcap::run {
namespace {

nlohmann::json Added(const nlohmann::json& user) { return nlohmann::json::parse(AddThumbnailFlags(user.dump())); }

TEST(ThumbnailFlagsTest, FetchesOneThumbnailBatchAtATime) {
    const nlohmann::json flags = Added({{"FIntOther", "3"}});
    EXPECT_EQ(flags.at("DFIntBatchThumbnailMaxReqests"), "1");
    EXPECT_EQ(flags.at("FIntOther"), "3");
}

// Roblox allows 5 batch requests a second per address.
TEST(ThumbnailFlagsTest, StartsAtMostFourBatchesASecond) {
    EXPECT_EQ(Added(nlohmann::json::object()).at("DFIntBatchThumbnailJobRunsPerSecond"), "4");
}

TEST(ThumbnailFlagsTest, KeepsTheUsersOwnValue) {
    const nlohmann::json flags =
        Added({{"DFIntBatchThumbnailMaxReqests", "4"}, {"DFIntBatchThumbnailJobRunsPerSecond", "30"}});
    EXPECT_EQ(flags.at("DFIntBatchThumbnailMaxReqests"), "4");
    EXPECT_EQ(flags.at("DFIntBatchThumbnailJobRunsPerSecond"), "30");
}

// A flag the client is not told to accept is silently dropped.
TEST(ThumbnailFlagsTest, NamesEveryFlagItAdds) {
    const std::vector<std::string_view> names = ThumbnailFlagNames();
    for (const auto& [name, value] : Added(nlohmann::json::object()).items()) {
        EXPECT_NE(std::ranges::find(names, name), names.end()) << name;
    }
}

TEST(ThumbnailFlagsTest, LeavesAnythingButAnObjectAlone) { EXPECT_EQ(AddThumbnailFlags("not json"), "not json"); }

}
}
