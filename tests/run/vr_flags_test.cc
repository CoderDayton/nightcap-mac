// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "vr_flags.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>

namespace nightcap::run {
namespace {

constexpr const char* kAppPolicy = "FStringAppConfigurationOverrideAppPolicy";
constexpr const char* kToolbarFlag = "FFlagSpatialUIEnableDrag";

nlohmann::json Added(const nlohmann::json& user, bool spatial_toolbar = true) {
    return nlohmann::json::parse(AddVrFlags(user.dump(), spatial_toolbar));
}

nlohmann::json PolicyOf(const nlohmann::json& flags) {
    return nlohmann::json::parse(flags.at(kAppPolicy).get<std::string>());
}

// A flag the client is not told to accept is silently dropped.
TEST(VrFlagsTest, NamesEveryFlagItAdds) {
    const std::vector<std::string_view> names = VrFlagNames();
    for (const auto& [name, value] : Added(nlohmann::json::object()).items()) {
        EXPECT_NE(std::ranges::find(names, name), names.end()) << name;
    }
}

TEST(VrFlagsTest, KeepsTheUsersOwnValues) {
    const nlohmann::json flags = Added({{"FFlagVRHaptics", "False"}, {kToolbarFlag, "False"}, {"FIntOther", "3"}});
    EXPECT_EQ(flags.at("FFlagVRHaptics"), "False");
    EXPECT_EQ(flags.at(kToolbarFlag), "False");
    EXPECT_EQ(flags.at("FIntOther"), "3");
    EXPECT_EQ(flags.at("FFlagEnableFlyoutSidePanel15"), "False");
}

TEST(VrFlagsTest, AddsTheToolbarOnlyWhenAsked) {
    EXPECT_TRUE(Added(nlohmann::json::object(), true).contains(kToolbarFlag));
    EXPECT_FALSE(Added(nlohmann::json::object(), false).contains(kToolbarFlag));
}

TEST(VrFlagsTest, ReplacesTheSidePanelWithTheMorePage) {
    const nlohmann::json policy = PolicyOf(Added(nlohmann::json::object()));
    EXPECT_EQ(policy.at("ThrottleFramerate"), false);
    EXPECT_EQ(policy.at("FlyoutSidePanelEnabled"), false);
    for (const char* key : {"MorePageContent", "MorePageContent2"}) {
        EXPECT_FALSE(policy.at(key).at("Navigation").empty()) << key;
        EXPECT_EQ(policy.at(key).at("Action"), nlohmann::json::array({"LogOut"})) << key;
    }
}

TEST(VrFlagsTest, MergesIntoTheUsersAppPolicy) {
    const nlohmann::json own = {{"Other", 1}, {"MorePageContent", "mine"}, {"ThrottleFramerate", true}};
    const nlohmann::json policy = PolicyOf(Added({{kAppPolicy, own.dump()}}));
    EXPECT_EQ(policy.at("Other"), 1);
    EXPECT_EQ(policy.at("MorePageContent"), "mine");
    EXPECT_EQ(policy.at("ThrottleFramerate"), false);
}

TEST(VrFlagsTest, LeavesWhatIsNotAnObjectAlone) {
    EXPECT_EQ(AddVrFlags("[1]", true), "[1]");
    EXPECT_EQ(AddVrFlags("not json", true), "not json");
}

}
}
