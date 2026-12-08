// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <stdlib.h>

#include <optional>
#include <string>

#include "config/load/checks.h"
#include "nightcap/runtime/env.h"

namespace nightcap::config {
namespace {

using testing::Clean;
using testing::MapEnvironment;
using testing::Says;
using testing::Text;
using testing::Why;

TEST(ConfigLoadTest, TheEnvironmentOverridesTheFile) {
    const MapEnvironment environment({
        {"NIGHTCAP_FRAME_RATE_LIMIT", "144"},
        {"NIGHTCAP_VSYNC", "off"},
        {"NIGHTCAP_PRESENT_MODE", "immediate"},
        {"NIGHTCAP_VULKAN_DEVICE", "NVIDIA GeForce RTX 4060"},
        {"NIGHTCAP_MEMORY_LIMIT_MB", "8192"},
        {"NIGHTCAP_GAMEMODE", "off"},
        {"NIGHTCAP_AUDIO_OUTPUT_DEVICE", "Environment Headset"},
        {"NIGHTCAP_WIN_HIGH_DPI", "0"},
        {"NIGHTCAP_SYSTEM_CURSOR", "on"},
        {"NIGHTCAP_HTTP_PROXY_HOST", "env-proxy.example.test"},
        {"NIGHTCAP_HTTP_PROXY_PORT", "1080"},
        {"NIGHTCAP_THEME", ""},
    });
    const std::string file = R"yaml(
appearance:
  theme: light
graphics:
  frame_rate_limit: 60
  vsync: on
  present_mode: fifo
  gpu: AMD Radeon 780M
performance:
  memory_limit_mb: 4096
  gamemode: auto
audio:
  output_device: YAML Speakers
window:
  high_dpi: true
network:
  proxy_host: yaml-proxy.example.test
  proxy_port: 8080
)yaml";
    const LoadResult loaded = Text(file, environment);
    ASSERT_TRUE(Clean(loaded)) << Why(loaded);
    const Settings& settings = loaded.settings;
    EXPECT_EQ(settings.graphics.frame_rate_limit.fixed_fps, 144);
    EXPECT_EQ(settings.graphics.vsync, Vsync::kOff);
    EXPECT_EQ(settings.graphics.present_mode, PresentMode::kImmediate);
    EXPECT_EQ(settings.graphics.gpu, "NVIDIA GeForce RTX 4060");
    EXPECT_EQ(settings.performance.memory_limit_mb, 8192);
    EXPECT_EQ(settings.performance.gamemode, GameMode::kOff);
    EXPECT_EQ(settings.audio.output_device, "Environment Headset");
    EXPECT_FALSE(settings.window.high_dpi);
    EXPECT_TRUE(settings.input.system_cursor);
    EXPECT_EQ(settings.appearance.theme, Theme::kLight);
    const std::optional<network::Proxy> proxy = EffectiveProxy(settings);
    ASSERT_TRUE(proxy.has_value());
    EXPECT_EQ(proxy->host, "env-proxy.example.test");
    EXPECT_EQ(proxy->port, 1080);
}

TEST(ConfigLoadTest, ABadEnvironmentVariableIsIgnoredForTheFilesValue) {
    const LoadResult over_file = Text("graphics:\n  vsync: on\n", MapEnvironment({{"NIGHTCAP_VSYNC", "auto"}}));
    ASSERT_TRUE(over_file) << over_file.error;
    EXPECT_EQ(over_file.settings.graphics.vsync, Vsync::kOn);
    ASSERT_EQ(over_file.ignored.size(), 1u);
    EXPECT_EQ(over_file.ignored[0].key, "NIGHTCAP_VSYNC");
    EXPECT_EQ(over_file.ignored[0].value, "");
    EXPECT_TRUE(Says(over_file.ignored[0].reason, "NIGHTCAP_VSYNC must be on or off"));

    const LoadResult over_default = Text("", MapEnvironment({{"NIGHTCAP_VSYNC", "sideways"}}));
    ASSERT_TRUE(over_default) << over_default.error;
    EXPECT_EQ(over_default.settings.graphics.vsync, Vsync::kOff);

    const LoadResult injected = Text("", MapEnvironment({{"NIGHTCAP_AUDIO_OUTPUT_DEVICE", "Speaker\nInjected"}}));
    ASSERT_TRUE(injected) << injected.error;
    EXPECT_EQ(injected.settings.audio.output_device, "default");
}

class ConfigExportTest : public ::testing::Test {
protected:
    void TearDown() override {
        for (const char* name :
             {"NIGHTCAP_VSYNC", "NIGHTCAP_KEYRING", "NIGHTCAP_FRAME_RATE_LIMIT", "NIGHTCAP_CA_BUNDLE",
              "NIGHTCAP_HTTP_PROXY_HOST", "NIGHTCAP_HTTP_PROXY_PORT", "NIGHTCAP_HTTP_PROXY_SCHEME",
              "NIGHTCAP_HTTP_PROXY_USERNAME", "NIGHTCAP_HTTP_PROXY_PASSWORD", "http_proxy", "https_proxy", "all_proxy",
              "no_proxy", "NO_PROXY"}) {
            ::unsetenv(name);
        }
    }
};

TEST_F(ConfigExportTest, WhatIsExportedLoadsBackTheSame) {
    const LoadResult loaded = Text(R"yaml(
auth:
  keyring: false
graphics:
  vsync: off
  frame_rate_limit: display
network:
  proxy_host: proxy.example.test
  proxy_port: 3128
  proxy_scheme: socks5
  proxy_username: "a b"
  proxy_password: "p@ss"
)yaml");
    ASSERT_TRUE(Clean(loaded)) << Why(loaded);
    std::string error;
    ASSERT_TRUE(ExportEnvironment(loaded.settings, &error)) << error;

    const runtime::ProcessEnvironment exported;
    EXPECT_EQ(exported.Get("NIGHTCAP_KEYRING"), "0");
    EXPECT_EQ(exported.Get("NIGHTCAP_VSYNC"), "off");
    EXPECT_EQ(exported.Get("NIGHTCAP_FRAME_RATE_LIMIT"), "display");
    EXPECT_EQ(exported.Get("NIGHTCAP_HTTP_PROXY_SCHEME"), "socks5h");
    EXPECT_EQ(exported.Get("all_proxy"), "socks5h://a%20b:p%40ss@proxy.example.test:3128");
    EXPECT_EQ(exported.Get("NIGHTCAP_CA_BUNDLE"), std::nullopt);

    const LoadResult again = LoadText(exported, "");
    ASSERT_TRUE(again) << again.error;
    EXPECT_FALSE(again.settings.auth.keyring);
    EXPECT_EQ(again.settings.graphics.vsync, Vsync::kOff);
    EXPECT_EQ(again.settings.graphics.frame_rate_limit.mode, FrameRateLimit::Mode::kDisplay);
    EXPECT_EQ(EffectiveProxy(again.settings)->host, "proxy.example.test");
}

}
}
