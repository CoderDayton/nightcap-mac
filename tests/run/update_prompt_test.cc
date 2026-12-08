// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update_prompt.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>

namespace nightcap::run {
namespace {

nlohmann::json Added(const nlohmann::json& user) { return nlohmann::json::parse(AddUpdatePromptFlags(user.dump())); }

TEST(UpdatePromptTest, ReportsNoUpdateUnderBothFlagKinds) {
    const nlohmann::json flags = Added({{"FIntOther", "3"}});
    EXPECT_EQ(flags.at("FStringDebugAppUpdateStatus"), "NotAvailable");
    EXPECT_EQ(flags.at("DFStringDebugAppUpdateStatus"), "NotAvailable");
    EXPECT_EQ(flags.at("FIntOther"), "3");
}

TEST(UpdatePromptTest, KeepsTheUsersOwnValue) {
    const nlohmann::json flags = Added({{"FStringDebugAppUpdateStatus", "Available"}});
    EXPECT_EQ(flags.at("FStringDebugAppUpdateStatus"), "Available");
}

// A flag the client is not told to accept is silently dropped.
TEST(UpdatePromptTest, NamesEveryFlagItAdds) {
    const std::vector<std::string_view> names = UpdatePromptFlagNames();
    for (const auto& [name, value] : Added(nlohmann::json::object()).items()) {
        EXPECT_NE(std::ranges::find(names, name), names.end()) << name;
    }
}

TEST(UpdatePromptTest, LeavesAnythingButAnObjectAlone) { EXPECT_EQ(AddUpdatePromptFlags("not json"), "not json"); }

}  // namespace
}  // namespace nightcap::run
