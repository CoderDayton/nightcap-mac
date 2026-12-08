// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/cross_keys.h"
#include "nightcap/config/load.h"
#include "settings/editor_fixture.h"

namespace nightcap::settings::testing {
namespace {

TEST_F(EditorTest, TheProxyRowSavesItsKeysTogether) {
    Open("version: 1\n");
    Put("network.proxy", std::string("proxy.lan:3128"));
    EXPECT_EQ(Loaded().network.proxy_host, "proxy.lan");
    EXPECT_EQ(Loaded().network.proxy_port, "3128");
    EXPECT_EQ(editor().Get("network.proxy"), Value(std::string("proxy.lan:3128")));
    for (const char* bad : {"proxy.lan", ":3128", "proxy.lan:"}) {
        const Result<ChangeSet> set = editor().Set("network.proxy", std::string(bad));
        ASSERT_FALSE(set.has_value()) << bad;
        EXPECT_EQ(set.error().message, "Write the proxy as host:port, like 127.0.0.1:8080");
    }
    EXPECT_FALSE(editor().Set("network.proxy", std::string("proxy.lan:99999")).has_value());
    Put("network.proxy_scheme", std::string("socks5h"));
    Put("network.proxy_username", std::string("me"));
    EXPECT_EQ(Loaded().network.proxy_password, "");
    Put("network.proxy", Value());
    const config::Settings cleared = Loaded();
    EXPECT_FALSE(cleared.network.proxy_host || cleared.network.proxy_scheme || cleared.network.proxy_username ||
                 cleared.network.proxy_password);
}

TEST_F(EditorTest, ProxyTypeAndLoginNeedAFixedProxy) {
    Open("version: 1\n");
    EXPECT_FALSE(editor().IsActive("network.proxy_scheme"));
    EXPECT_FALSE(editor().IsActive("network.proxy_username"));
    const Result<ChangeSet> set = editor().Set("network.proxy", std::string("127.0.0.1:8080"));
    ASSERT_TRUE(set.has_value());
    EXPECT_TRUE(Contains(set->enabled, "network.proxy_scheme"));
    EXPECT_TRUE(Contains(set->enabled, "network.proxy_username"));
    EXPECT_FALSE(editor().IsActive("network.proxy_password"));
    Put("network.proxy_username", std::string("me"));
    EXPECT_TRUE(editor().IsActive("network.proxy_password"));
    Put("network.proxy_password", Value());
    EXPECT_EQ(Loaded().network.proxy_password, "");
    Put("network.proxy_username", std::string());
    EXPECT_FALSE(Loaded().network.proxy_username || Loaded().network.proxy_password);
}

TEST_F(EditorTest, TheSystemProxyLeavesAnEmptyFixedProxyInactive) {
    Open("version: 1\n");
    EXPECT_TRUE(editor().IsActive("network.proxy"));
    Put("network.use_system_proxy", true);
    EXPECT_FALSE(editor().IsActive("network.proxy"));
}

TEST_F(EditorTest, AConflictIsRefusedBeforeTheWriteWithAShortReason) {
    Open("version: 1\nnetwork:\n  use_system_proxy: true\n");
    const std::string before = Disk();
    EXPECT_EQ(editor().Conflict("integrations.fleasion.enabled"),
              "Fleasion cannot be used with the system proxy or another fixed proxy.");
    const Result<ChangeSet> set = editor().Set("integrations.fleasion.enabled", true);
    ASSERT_FALSE(set.has_value());
    EXPECT_EQ(set.error().message, "Fleasion cannot be used with the system proxy or another fixed proxy.");
    EXPECT_EQ(Disk(), before);
    const Result<ChangeSet> off = editor().Set("network.use_system_proxy", false);
    ASSERT_TRUE(off.has_value());
    EXPECT_TRUE(Contains(off->conflicts, "integrations.fleasion.enabled"));
    EXPECT_FALSE(editor().Conflict("integrations.fleasion.enabled"));
    Put("integrations.fleasion.enabled", true);
    EXPECT_EQ(editor().Conflict("network.use_system_proxy"), editor().Check("network.use_system_proxy", true));
}

TEST_F(EditorTest, TheLoaderAndTheEditorShareOneCrossKeyTable) {
    for (const config::CrossKeyRule& rule : config::CrossKeyRules()) {
        EXPECT_FALSE(rule.message.empty());
        EXPECT_FALSE(rule.reason.empty());
        EXPECT_FALSE(rule.keys.empty());
    }
    const config::LoadResult loaded = config::LoadText(test_support::MapEnvironment(),
                                                       "version: 1\nnetwork:\n  use_system_proxy: true\n"
                                                       "  proxy_host: h\n  proxy_port: '1'\n");
    ASSERT_FALSE(loaded);
    ASSERT_NE(config::BrokenCrossKeyRule(loaded.settings), nullptr);
    EXPECT_EQ(loaded.error, config::BrokenCrossKeyRule(loaded.settings)->message);
}

TEST_F(EditorTest, ASwitchedOffBlockLeavesItsOtherRowsInactive) {
    Open("version: 1\n");
    EXPECT_TRUE(editor().IsActive("integrations.discord_rpc.join.button_label"));
    const Result<ChangeSet> off = editor().Set("integrations.discord_rpc.join.enabled", false);
    ASSERT_TRUE(off.has_value());
    EXPECT_TRUE(Contains(off->enabled, "integrations.discord_rpc.join.button_label"));
    EXPECT_TRUE(editor().IsActive("integrations.discord_rpc.join.enabled"));
    Put("integrations.discord_rpc.join.enabled", true);
    Put("integrations.discord_rpc.enabled", false);
    EXPECT_FALSE(editor().IsActive("integrations.discord_rpc.join.button_label"));
    EXPECT_FALSE(editor().IsActive("integrations.discord_rpc.join.enabled"));
    EXPECT_TRUE(editor().IsActive("integrations.discord_rpc.enabled"));
    EXPECT_FALSE(editor().IsActive("integrations.fleasion.clear_cache_on_launch"));
}

TEST_F(EditorTest, HostsRoutingLeavesTheFleasionPortInactive) {
    Open("version: 1\nintegrations:\n  fleasion:\n    enabled: true\n");
    EXPECT_TRUE(editor().IsActive("integrations.fleasion.proxy_port"));
    Put("integrations.fleasion.proxy_mode", std::string("hosts"));
    EXPECT_FALSE(editor().IsActive("integrations.fleasion.proxy_port"));
}

TEST_F(EditorTest, SkyAndFontNeedCustomAssets) {
    Open("version: 1\n");
    EXPECT_TRUE(editor().IsActive("sky"));
    const Result<ChangeSet> off = editor().Set("assets.overlay", false);
    ASSERT_TRUE(off.has_value());
    EXPECT_TRUE(Contains(off->enabled, "sky"));
    EXPECT_FALSE(editor().IsActive("font"));
}

TEST_F(EditorTest, OverlayPositionNeedsAStatShownAndOffsetNeedsTheLocation) {
    Open("version: 1\n");
    EXPECT_FALSE(editor().IsActive("overlay.position"));
    EXPECT_FALSE(editor().IsActive("overlay.location_offset"));
    Put("overlay.ping", true);
    EXPECT_TRUE(editor().IsActive("overlay.position"));
    Put("overlay.location", true);
    EXPECT_TRUE(editor().IsActive("overlay.location_offset"));
    EXPECT_FALSE(editor().Set("overlay.position", std::string("top_left")).has_value());
}

TEST_F(EditorTest, TheOldServerInfoKeyIsReadAndReplacedOnTheFirstEdit) {
    Open("version: 1\noverlay:\n  server_info: notice\n");
    EXPECT_EQ(editor().Get("overlay.location"), Value(true));
    EXPECT_TRUE(editor().IsChanged("overlay.location"));
    Put("overlay.location", Value());
    EXPECT_EQ(editor().Get("overlay.location"), Value(false));
    EXPECT_FALSE(editor().IsChanged("overlay.location"));
    EXPECT_EQ(Disk().find("server_info: notice"), Disk().find("# server_info: notice") + 2);
    Open("version: 1\noverlay:\n  server_info: always\n  location: false\n");
    EXPECT_EQ(editor().Get("overlay.location"), Value(false));
    Open("version: 1\noverlay:\n  server_info: off\n");
    EXPECT_EQ(editor().Get("overlay.location"), Value(false));
}

TEST_F(EditorTest, AChangedRowIsTheOnlyOneAndResetPutsItBack) {
    Open();
    Put("overlay.position", std::string("top_right"));
    for (const Setting& setting : Catalogue()) {
        EXPECT_EQ(editor().IsChanged(setting.key), setting.key == "overlay.position") << setting.key;
    }
    ASSERT_TRUE(editor().Reset("overlay.position").has_value());
    EXPECT_FALSE(editor().IsChanged("overlay.position"));
    Put("network.proxy", std::string("127.0.0.1:1"));
    Put("network.proxy_scheme", std::string("https"));
    EXPECT_FALSE(editor().IsChanged("network.proxy_scheme"));
}

TEST_F(EditorTest, ResetCanTakeOutTheLastKey) {
    Open("version: 1\ngraphics:\n  vsync: on\n");
    EXPECT_TRUE(editor().IsChanged("graphics.vsync"));
    ASSERT_TRUE(editor().Reset("graphics.vsync").has_value());
    EXPECT_FALSE(editor().IsSet("graphics.vsync"));
    Loaded();
}

TEST_F(EditorTest, FrameRatesAreTyped) {
    Open("version: 1\n");
    Put("graphics.frame_rate_limit", FrameRate{FrameRate::Mode::kFixed, 144});
    EXPECT_EQ(Loaded().graphics.frame_rate_limit.fixed_fps, 144);
    Put("graphics.frame_rate_limit", FrameRate{FrameRate::Mode::kDisplay, 0});
    EXPECT_EQ(editor().Get("graphics.frame_rate_limit"), Value(FrameRate{FrameRate::Mode::kDisplay, 0}));
    Put("graphics.frame_rate_limit", FrameRate{});
    EXPECT_FALSE(editor().IsSet("graphics.frame_rate_limit"));
    EXPECT_FALSE(editor().Set("graphics.frame_rate_limit", FrameRate{FrameRate::Mode::kFixed, 0}).has_value());
}

}
}
