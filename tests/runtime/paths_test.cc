// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/paths.h"

#include <gtest/gtest.h>

#include "support/map_environment.h"

namespace nightcap::runtime {
namespace {

using nightcap::test_support::MapEnvironment;

TEST(EnvironmentTest, GetOrTreatsEmptyAsUnset) {
  const MapEnvironment environment({{"EMPTY", ""}, {"SET", "value"}});
  EXPECT_EQ(environment.GetOr("EMPTY", "fallback"), "fallback");
  EXPECT_EQ(environment.GetOr("MISSING", "fallback"), "fallback");
  EXPECT_EQ(environment.GetOr("SET", "fallback"), "value");
  EXPECT_TRUE(environment.HasNonEmpty("SET"));
  EXPECT_FALSE(environment.HasNonEmpty("EMPTY"));
  EXPECT_FALSE(environment.HasNonEmpty("MISSING"));
}

TEST(EnvironmentTest, EnabledMeansSetNonEmptyAndNotZero) {
  const MapEnvironment environment({{"ZERO", "0"}, {"EMPTY", ""}, {"ONE", "1"}, {"WORD", "yes"}, {"ZEROS", "00"}});
  EXPECT_FALSE(enabled(environment, "ZERO"));
  EXPECT_FALSE(enabled(environment, "EMPTY"));
  EXPECT_FALSE(enabled(environment, "MISSING"));
  EXPECT_TRUE(enabled(environment, "ONE"));
  EXPECT_TRUE(enabled(environment, "WORD"));
  EXPECT_TRUE(enabled(environment, "ZEROS"));
  EXPECT_FALSE(enabled(std::nullopt));
}

TEST(EnvironmentTest, ProcessEnvironmentReadsTheLiveEnvironment) {
  ASSERT_EQ(::setenv("NIGHTCAP_PATHS_TEST_VALUE", "live", 1), 0);
  EXPECT_EQ(ProcessEnvironment().Get("NIGHTCAP_PATHS_TEST_VALUE"), "live");
  ASSERT_EQ(::unsetenv("NIGHTCAP_PATHS_TEST_VALUE"), 0);
  EXPECT_EQ(ProcessEnvironment().Get("NIGHTCAP_PATHS_TEST_VALUE"), std::nullopt);
}

TEST(PathsTest, DefaultsFollowHome) {
  const Paths paths = Paths::FromEnvironment(MapEnvironment({{"HOME", "/home/u"}}));
  EXPECT_EQ(paths.home(), "/home/u");
  EXPECT_EQ(paths.config_root(), "/home/u/.config/nightcap");
  EXPECT_EQ(paths.data_root(), "/home/u/.local/share/nightcap");
  EXPECT_EQ(paths.cache_root(), "/home/u/.cache/nightcap");
  EXPECT_EQ(paths.state_root(), "/home/u/.local/state/nightcap");
  EXPECT_EQ(paths.config_file(), "/home/u/.config/nightcap/config.yaml");
  EXPECT_EQ(paths.config_file_0x(), "/home/u/.config/mocktail/config.yaml");
  EXPECT_EQ(paths.cookie_file(), "/home/u/.local/share/nightcap/auth/roblox.cookie");
  EXPECT_EQ(paths.cookie_jar_file(), "/home/u/.local/share/nightcap/auth/roblox.cookies.json");
  EXPECT_EQ(paths.logs_root(), "/home/u/.local/state/nightcap/logs");
  EXPECT_EQ(paths.sky_library_dir(), "/home/u/.local/share/nightcap/skies");
  EXPECT_EQ(paths.custom_font_dir(), "/home/u/.local/share/nightcap/custom_font");
  EXPECT_EQ(paths.custom_font_overlay_dir(), "/home/u/.local/share/nightcap/custom_font_overlay");
  EXPECT_EQ(paths.asset_overlay_dir(), "/home/u/.local/share/nightcap/asset_overlay");
  EXPECT_EQ(paths.texture_override_dir(), "/home/u/.config/nightcap/textures");
  EXPECT_TRUE(paths.ignored_overrides().empty());
}

TEST(PathsTest, NoHomeFallsBackToRoot) {
  EXPECT_EQ(Paths::FromEnvironment(MapEnvironment()).config_root(), "/root/.config/nightcap");
}

TEST(PathsTest, OnlyAbsoluteXdgValuesCount) {
  const Paths paths = Paths::FromEnvironment(MapEnvironment({{"HOME", "/home/u"},
                                                             {"XDG_CONFIG_HOME", "/x/config"},
                                                             {"XDG_DATA_HOME", "relative/data"},
                                                             {"XDG_CACHE_HOME", ""},
                                                             {"XDG_STATE_HOME", "/x/state"}}));
  EXPECT_EQ(paths.config_root(), "/x/config/nightcap");
  EXPECT_EQ(paths.data_root(), "/home/u/.local/share/nightcap");
  EXPECT_EQ(paths.cache_root(), "/home/u/.cache/nightcap");
  EXPECT_EQ(paths.state_root(), "/x/state/nightcap");
  EXPECT_EQ(paths.config_file_0x(), "/x/config/mocktail/config.yaml");
}

TEST(PathsTest, OverridesWinAndEmptyOverridesAreIgnored) {
  const Paths paths = Paths::FromEnvironment(MapEnvironment({{"HOME", "/home/u"},
                                                             {"NIGHTCAP_CONFIG_ROOT", "/o/config"},
                                                             {"NIGHTCAP_DATA_ROOT", "/o/data"},
                                                             {"NIGHTCAP_CACHE_ROOT", ""},
                                                             {"NIGHTCAP_STATE_ROOT", "/o/state"},
                                                             {"NIGHTCAP_ASSET_OVERLAY_DIR", ""},
                                                             {"NIGHTCAP_TEXTURE_OVERRIDE_DIR", "/o/textures"}}));
  EXPECT_EQ(paths.config_root(), "/o/config");
  EXPECT_EQ(paths.data_root(), "/o/data");
  EXPECT_EQ(paths.cache_root(), "/home/u/.cache/nightcap");
  EXPECT_EQ(paths.state_root(), "/o/state");
  EXPECT_EQ(paths.config_file_0x(), "/home/u/.config/mocktail/config.yaml");
  EXPECT_EQ(paths.asset_overlay_dir(), "/o/data/asset_overlay");
  EXPECT_EQ(paths.texture_override_dir(), "/o/textures");
  EXPECT_TRUE(paths.ignored_overrides().empty());
}

TEST(PathsTest, RelativeRootOverridesFallBackAndAreReported) {
  const Paths paths = Paths::FromEnvironment(MapEnvironment(
      {{"HOME", "/home/u"}, {"NIGHTCAP_STATE_ROOT", "state"}, {"NIGHTCAP_DATA_ROOT", "./data"}}));
  EXPECT_EQ(paths.state_root(), "/home/u/.local/state/nightcap");
  EXPECT_EQ(paths.data_root(), "/home/u/.local/share/nightcap");
  EXPECT_EQ(paths.ignored_overrides(), (std::vector<std::string>{"NIGHTCAP_DATA_ROOT", "NIGHTCAP_STATE_ROOT"}));
}

TEST(PathsTest, EnsureDirectoryRefusesWhatIsNotADirectory) {
  EXPECT_FALSE(Paths::EnsureDirectory(""));
  EXPECT_FALSE(Paths::EnsureDirectory("/proc/self/status"));
  EXPECT_TRUE(Paths::EnsureDirectory("/proc"));
}

}
}
