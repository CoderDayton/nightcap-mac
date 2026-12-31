// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/launch_flags.h"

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

// Studio's mapped memory-profile file can be truncated under it at startup.
TEST(LaunchFlagsTest, StudioWritesItsMemoryProfileWithoutAMapping) {
    const nlohmann::json flags = nlohmann::json::parse(StudioLaunchFlags());
    EXPECT_EQ(flags.at("FIntMmapForMemProfStorageThrottle"), "0");
}

TEST(LaunchFlagsTest, OnlyStudioKeepsItsCacheIndexWithItsDownloads) {
    const nlohmann::json studio = nlohmann::json::parse(StudioLaunchFlags());
    const nlohmann::json player = With(nlohmann::json::object());
    for (const char* location : {"FIntRbxStorageDBLocation", "FIntRbxStorageFCLocation"}) {
        EXPECT_EQ(studio.value(location, ""), "2") << location;
        EXPECT_FALSE(player.contains(location)) << location;
    }
}

TEST(LaunchFlagsTest, OnlyStudioDrawsItsMenuBarInTheWindow) {
    const nlohmann::json studio = nlohmann::json::parse(StudioLaunchFlags());
    const nlohmann::json player = With(nlohmann::json::object());
    for (const char* flag : {"FFlagDebugForceSystemMenuToShowOnMac", "FFlagEnableLuauSystemMenu2"}) {
        EXPECT_EQ(studio.value(flag, ""), "True") << flag;
        EXPECT_FALSE(player.contains(flag)) << flag;
    }
}

TEST(LaunchFlagsTest, StudioDrawsItsTitleBarWhenTheMacOneIsOn) {
    constexpr const char* kFlag = "FFlagStudioCustomWindowChrome5";
    const auto flag = [&](bool on) {
        return nlohmann::json::parse(StudioLaunchFlags(0, std::nullopt, std::nullopt, on)).value(kFlag, "");
    };
    EXPECT_EQ(flag(true), "True");
    EXPECT_EQ(flag(false), "");
}

TEST(LaunchFlagsTest, StudioRunsAtAFasterScreensRateUnlessTheUserPickedOne) {
    constexpr const char* kTarget = "DFIntTaskSchedulerTargetFps";
    const auto studio = [&](double hz, std::optional<long long> saved) {
        return nlohmann::json::parse(StudioLaunchFlags(hz, saved)).value(kTarget, "");
    };
    EXPECT_EQ(studio(120, -1), "120");
    EXPECT_EQ(studio(143.91, std::nullopt), "144");
    EXPECT_EQ(studio(120, 60), "");
    EXPECT_EQ(studio(59.94, -1), "");
    EXPECT_EQ(studio(30, -1), "");
    EXPECT_EQ(studio(0, -1), "");
    EXPECT_FALSE(With(nlohmann::json::object()).contains(kTarget));
}

TEST(LaunchFlagsTest, StudiosOwnLimitBeatsItsSavedCapAndTheScreen) {
    constexpr const char* kTarget = "DFIntTaskSchedulerTargetFps";
    EXPECT_EQ(nlohmann::json::parse(StudioLaunchFlags(144, 60, 30)).value(kTarget, ""), "30");
    EXPECT_EQ(nlohmann::json::parse(StudioLaunchFlags(0, std::nullopt, 9999)).value(kTarget, ""), "9999");
}

TEST(LaunchFlagsTest, StudiosOwnFileBeatsEveryLaunchDefault) {
    const nlohmann::json studio = nlohmann::json::parse(StudioLaunchFlags(
        144, -1, 30, false, R"({"DFIntTaskSchedulerTargetFps":"60","FFlagEnableLuauSystemMenu2":"False"})"));
    EXPECT_EQ(studio.value("DFIntTaskSchedulerTargetFps", ""), "60");
    EXPECT_EQ(studio.value("FFlagEnableLuauSystemMenu2", ""), "False");
    EXPECT_EQ(studio.value("FIntMmapForMemProfStorageThrottle", ""), "0");
}

}  // namespace
}  // namespace nightcap::run
