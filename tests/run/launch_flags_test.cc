// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch_flags.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace nightcap::run {
namespace {

nlohmann::json With(const nlohmann::json& user, bool high_dpi = false) {
    return nlohmann::json::parse(AddLaunchFlags(user.dump(), high_dpi));
}

// Left to itself the client picks up to 4x.
TEST(LaunchFlagsTest, TurnsMsaaOff) { EXPECT_EQ(With(nlohmann::json::object()).at("FIntDebugForceMSAASamples"), "1"); }

TEST(LaunchFlagsTest, HighDpiDefaultsToFullResolutionUnlessOverridden) {
    constexpr auto flag = "DFFlagDisableDPIScale";
    const auto empty = nlohmann::json::object();
    EXPECT_FALSE(With(empty).contains(flag));
    EXPECT_EQ(With(empty, true).at(flag), "True");
    EXPECT_EQ(With({{flag, "False"}}, true).at(flag), "False");
    EXPECT_EQ(With({{flag, "True"}}).at(flag), "True");
}

TEST(LaunchFlagsTest, KeepsTheUsersOwnValues) {
    const nlohmann::json flags = With({{"FIntDebugForceMSAASamples", "4"}, {"FIntOther", "3"}});
    EXPECT_EQ(flags.at("FIntDebugForceMSAASamples"), "4");
    EXPECT_EQ(flags.at("FIntOther"), "3");
}

// Only flags on the client's own allowlist: nothing past it is ever forced.
TEST(LaunchFlagsTest, AddsOnlyFlagsTheClientAppliesOnItsOwn) {
    const nlohmann::json flags = With(nlohmann::json::object(), true);
    EXPECT_EQ(flags.size(), 2u);
    EXPECT_FALSE(flags.contains("FStringDebugAppUpdateStatus"));
    EXPECT_FALSE(flags.contains("DFStringDebugAppUpdateStatus"));
    EXPECT_FALSE(flags.contains("DFIntBatchThumbnailMaxReqests"));
    EXPECT_FALSE(flags.contains("DFIntBatchThumbnailJobRunsPerSecond"));
}

TEST(LaunchFlagsTest, LeavesAnythingButAnObjectAlone) { EXPECT_EQ(AddLaunchFlags("not json", true), "not json"); }

}  // namespace
}  // namespace nightcap::run
