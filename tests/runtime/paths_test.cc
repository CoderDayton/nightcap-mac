// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/paths.h"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace nightcap::runtime {
namespace {

class MapEnvironment final : public Environment {
 public:
  explicit MapEnvironment(std::unordered_map<std::string, std::string> values) : values_(std::move(values)) {}
  std::optional<std::string> Get(std::string_view name) const override {
    const auto found = values_.find(std::string(name));
    return found == values_.end() ? std::nullopt : std::optional<std::string>(found->second);
  }

 private:
  std::unordered_map<std::string, std::string> values_;
};

TEST(PathsTest, DefaultsToNightcapFolders) {
  const Paths paths = Paths::FromEnvironment(MapEnvironment({{"HOME", "/home/u"}}));
  EXPECT_EQ(paths.config_file(), "/home/u/.config/nightcap/config.yaml");
  EXPECT_EQ(paths.config_file_0x(), "/home/u/.config/mocktail/config.yaml");
  EXPECT_EQ(paths.data_root(), "/home/u/.local/share/nightcap");
  EXPECT_EQ(paths.cache_root(), "/home/u/.cache/nightcap");
  EXPECT_EQ(paths.logs_root(), "/home/u/.local/state/nightcap/logs");
  EXPECT_EQ(paths.downloads_root(), "/home/u/.cache/nightcap/downloads");
  EXPECT_EQ(paths.asset_overlay_dir(), "/home/u/.local/share/nightcap/asset_overlay");
  EXPECT_EQ(paths.texture_override_dir(), "/home/u/.config/nightcap/textures");
  EXPECT_EQ(paths.sky_library_dir(), "/home/u/.local/share/nightcap/skies");
}

TEST(PathsTest, FollowsAbsoluteXdgHomesOnly) {
  const Paths paths = Paths::FromEnvironment(MapEnvironment({
      {"HOME", "/home/u"},
      {"XDG_CONFIG_HOME", "/xdg/config"},
      {"XDG_STATE_HOME", "/xdg/state"},
      {"XDG_DATA_HOME", "relative/data"},
      {"XDG_CACHE_HOME", ""},
  }));
  EXPECT_EQ(paths.config_root(), "/xdg/config/nightcap");
  EXPECT_EQ(paths.config_file_0x(), "/xdg/config/mocktail/config.yaml");
  EXPECT_EQ(paths.state_root(), "/xdg/state/nightcap");
  EXPECT_EQ(paths.data_root(), "/home/u/.local/share/nightcap");
  EXPECT_EQ(paths.cache_root(), "/home/u/.cache/nightcap");
}

TEST(PathsTest, NightcapOverridesWin) {
  const Paths paths = Paths::FromEnvironment(MapEnvironment({
      {"HOME", "/home/u"},
      {"XDG_CONFIG_HOME", "/xdg/config"},
      {"NIGHTCAP_CONFIG_ROOT", "/o/config"},
      {"NIGHTCAP_DATA_ROOT", "/o/data"},
      {"NIGHTCAP_CACHE_ROOT", "/o/cache"},
      {"NIGHTCAP_STATE_ROOT", "/o/state"},
      {"NIGHTCAP_TEXTURE_OVERRIDE_DIR", "/o/textures"},
      {"NIGHTCAP_ASSET_OVERLAY_DIR", ""},
  }));
  EXPECT_EQ(paths.config_file(), "/o/config/config.yaml");
  EXPECT_EQ(paths.config_file_0x(), "/xdg/config/mocktail/config.yaml");
  EXPECT_EQ(paths.data_root(), "/o/data");
  EXPECT_EQ(paths.cache_root(), "/o/cache");
  EXPECT_EQ(paths.logs_root(), "/o/state/logs");
  EXPECT_EQ(paths.texture_override_dir(), "/o/textures");
  EXPECT_EQ(paths.asset_overlay_dir(), "/o/data/asset_overlay");
}

TEST(PathsTest, EnsureDirectoryRefusesAFileAndAnEmptyPath) {
  std::error_code error;
  EXPECT_FALSE(Paths::EnsureDirectory("", &error));
  EXPECT_FALSE(Paths::EnsureDirectory("/proc/self/status", &error));
  EXPECT_TRUE(Paths::EnsureDirectory("/proc", &error)) << error.message();
}

}  // namespace
}  // namespace nightcap::runtime
