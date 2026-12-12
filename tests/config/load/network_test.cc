// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>

#include "config/load/checks.h"

namespace nightcap::config {
namespace {

using testing::Clean;
using testing::MapEnvironment;
using testing::Says;
using testing::Text;
using testing::Why;

LoadResult Discord(const std::string& settings) { return Text("integrations:\n  discord_rpc:\n" + settings); }

TEST(ConfigLoadTest, DiscordPresenceFieldsMayBeEmptyButNotHoldControlBytes) {
    const LoadResult emptied =
        Discord("    text:\n      state: \"\"\n      title: \"\"\n    images:\n      large: \"\"\n");
    ASSERT_TRUE(Clean(emptied)) << Why(emptied);
    EXPECT_EQ(emptied.settings.discord_rpc.text.state, "");
    EXPECT_EQ(emptied.settings.discord_rpc.text.title, "");
    EXPECT_EQ(emptied.settings.discord_rpc.images.large, "");

    const std::string bad_text = Why(Discord("    text:\n      playing: \"\"\n      state: \"a\\nb\"\n"));
    EXPECT_TRUE(Says(bad_text, "text.playing must be non-empty"));
    EXPECT_TRUE(Says(bad_text, "text.state must be bounded"));
    EXPECT_TRUE(Says(Why(Discord("    application_id: 12345\n")), "must be a Discord snowflake"));

    const LoadResult own_app = Discord("    application_id: \"123456789012345678\"\n    join:\n      enabled: false\n");
    ASSERT_TRUE(Clean(own_app)) << Why(own_app);
    EXPECT_EQ(own_app.settings.discord_rpc.application_id, "123456789012345678");
    EXPECT_FALSE(own_app.settings.discord_rpc.join_enabled);
}

TEST(ConfigLoadTest, DiscordAppIsPickedByNameAndAnOwnIdReplacesIt) {
    const Settings defaults;
    EXPECT_EQ(defaults.discord_rpc.app, DiscordApp::kNightcap);
    EXPECT_TRUE(defaults.discord_rpc.game_status);
    EXPECT_EQ(defaults.discord_rpc.application_id, "");

    const LoadResult roblox = Discord("    app: roblox\n    game_status: false\n");
    ASSERT_TRUE(Clean(roblox)) << Why(roblox);
    EXPECT_EQ(roblox.settings.discord_rpc.app, DiscordApp::kRoblox);
    EXPECT_FALSE(roblox.settings.discord_rpc.game_status);
    EXPECT_EQ(DiscordApplicationId(roblox.settings.discord_rpc), kRobloxDiscordApplicationId);
    EXPECT_FALSE(Clean(Discord("    app: steam\n")));

    const LoadResult own = Discord("    app: roblox\n    application_id: \"123456789012345678\"\n");
    ASSERT_TRUE(Clean(own)) << Why(own);
    EXPECT_EQ(DiscordApplicationId(own.settings.discord_rpc), "123456789012345678");

    DiscordRpcSettings bundled_saved;
    bundled_saved.app = DiscordApp::kRoblox;
    bundled_saved.application_id = DiscordApplicationId(DiscordRpcSettings{});
    EXPECT_EQ(DiscordApplicationId(bundled_saved), kRobloxDiscordApplicationId);
}

TEST(ConfigLoadTest, RefusesAnIncompleteOrInvalidProxy) {
    const LoadResult host_only = Text("network:\n  proxy_host: proxy.example.test\n");
    EXPECT_FALSE(host_only);
    EXPECT_TRUE(Says(host_only.error, "configured together"));

    const LoadResult with_scheme = Text("network:\n  proxy_host: http://proxy.example.test\n  proxy_port: 8080\n");
    EXPECT_FALSE(with_scheme);
    EXPECT_TRUE(Says(with_scheme.error, "without a scheme"));

    EXPECT_FALSE(Text("network:\n  proxy_host: proxy.example.test/path\n  proxy_port: 8080\n"));
    EXPECT_FALSE(Text("network:\n  proxy_host: a\n  proxy_port: 1\n  proxy_username: user\n"));
    EXPECT_FALSE(Text("network:\n  use_system_proxy: true\n  proxy_host: a\n  proxy_port: 1\n"));
}

TEST(ConfigLoadTest, ABadProxyIsNeverLeftOut) {
    const LoadResult loaded = Text("network:\n  proxy_host: proxy.example\n  proxy_port: 65536\n");
    EXPECT_FALSE(loaded);
    EXPECT_TRUE(loaded.ignored.empty());
    EXPECT_TRUE(Says(loaded.error, "1 to 65535"));
}

TEST(ConfigLoadTest, LoadsTheSystemProxyFlagWithoutAFixedEndpoint) {
    const LoadResult loaded = Text("network:\n  use_system_proxy: true\n");
    ASSERT_TRUE(Clean(loaded)) << Why(loaded);
    EXPECT_TRUE(loaded.settings.network.use_system_proxy);
    EXPECT_EQ(EffectiveProxy(loaded.settings), std::nullopt);
}

}
}
