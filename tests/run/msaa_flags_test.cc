// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "msaa_flags.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>

namespace nightcap::run {
namespace {

nlohmann::json Added(const nlohmann::json& user) { return nlohmann::json::parse(AddMsaaFlags(user.dump())); }

TEST(MsaaFlagsTest, TurnsMsaaOffByDefault) {
    const nlohmann::json flags = Added({{"FIntOther", "3"}});
    EXPECT_EQ(flags.at("FIntDebugForceMSAASamples"), "1");
    EXPECT_EQ(flags.at("FIntOther"), "3");
}

TEST(MsaaFlagsTest, KeepsTheUsersOwnValue) {
    EXPECT_EQ(Added({{"FIntDebugForceMSAASamples", "4"}}).at("FIntDebugForceMSAASamples"), "4");
}

// A flag the client is not told to accept is silently dropped.
TEST(MsaaFlagsTest, NamesEveryFlagItAdds) {
    const std::vector<std::string_view> names = MsaaFlagNames();
    for (const auto& [name, value] : Added(nlohmann::json::object()).items()) {
        EXPECT_NE(std::ranges::find(names, name), names.end()) << name;
    }
}

TEST(MsaaFlagsTest, LeavesAnythingButAnObjectAlone) { EXPECT_EQ(AddMsaaFlags("not json"), "not json"); }

}
}
