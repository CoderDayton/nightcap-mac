// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch_flags.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string_view>
#include <vector>

namespace nightcap::run {
namespace {

nlohmann::json With(const nlohmann::json& user) { return nlohmann::json::parse(AddLaunchFlags(user.dump())); }

// Held on an earlier build, the client must not stop Play at "Update Required".
TEST(LaunchFlagsTest, AnswersTheUpdateCheckWithNoUpdateUnderBothKinds) {
    const nlohmann::json flags = With({{"FIntOther", "3"}});
    EXPECT_EQ(flags.at("FStringDebugAppUpdateStatus"), "NotAvailable");
    EXPECT_EQ(flags.at("DFStringDebugAppUpdateStatus"), "NotAvailable");
    EXPECT_EQ(flags.at("FIntOther"), "3");
}

TEST(LaunchFlagsTest, FetchesOneThumbnailBatchAtMostFourTimesASecond) {
    const nlohmann::json flags = With(nlohmann::json::object());
    EXPECT_EQ(flags.at("DFIntBatchThumbnailMaxReqests"), "1");
    EXPECT_EQ(flags.at("DFIntBatchThumbnailJobRunsPerSecond"), "4");
}

// Left to itself the client picks up to 4x.
TEST(LaunchFlagsTest, TurnsMsaaOff) { EXPECT_EQ(With(nlohmann::json::object()).at("FIntDebugForceMSAASamples"), "1"); }

TEST(LaunchFlagsTest, KeepsTheUsersOwnValues) {
    const nlohmann::json flags =
        With({{"DFIntBatchThumbnailMaxReqests", "2"}, {"DFIntBatchThumbnailJobRunsPerSecond", "8"}});
    EXPECT_EQ(flags.at("DFIntBatchThumbnailMaxReqests"), "2");
    EXPECT_EQ(flags.at("DFIntBatchThumbnailJobRunsPerSecond"), "8");
    EXPECT_EQ(With({{"FIntDebugForceMSAASamples", "4"}}).at("FIntDebugForceMSAASamples"), "4");
}

// The client drops a flag Roblox's allowlist doesn't name unless Nightcap marks it allowed. MSAA is on the
// list already.
TEST(LaunchFlagsTest, NamesEveryFlagOutsideTheAllowlist) {
    const std::vector<std::string_view> names = LaunchFlagNames();
    for (const auto& [name, value] : With(nlohmann::json::object()).items()) {
        if (name == "FIntDebugForceMSAASamples") {
            EXPECT_EQ(std::ranges::find(names, name), names.end()) << name;
        } else {
            EXPECT_NE(std::ranges::find(names, name), names.end()) << name;
        }
    }
}

TEST(LaunchFlagsTest, LeavesAnythingButAnObjectAlone) { EXPECT_EQ(AddLaunchFlags("not json"), "not json"); }

}  // namespace
}  // namespace nightcap::run
