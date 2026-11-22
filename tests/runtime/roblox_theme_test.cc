// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/roblox_theme.h"

#include <gtest/gtest.h>
#include <unistd.h>

#define JSON_NOEXCEPTION 1
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>

namespace nightcap::runtime {
namespace {

namespace fs = std::filesystem;

class RobloxThemeTest : public ::testing::Test {
 protected:
  void SetUp() override {
    dir_ = fs::path(::testing::TempDir()) / ("roblox_theme_" + std::to_string(getpid()));
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    std::ofstream(dir_ / "default.json") << R"({"ForceTheme":"","Source":"default"})";
  }
  void TearDown() override { fs::remove_all(dir_); }

  void CachePolicy(const nlohmann::json& policy) {
    const nlohmann::json configuration = {{"GUAC:-1:app-policy", policy.dump()}};
    std::ofstream(dir_ / "appStorage.json") << nlohmann::json{{"AppConfiguration", configuration.dump()}}.dump();
  }

  // The policy the merged flags carry, or null.
  nlohmann::json Policy(std::string_view theme, std::string_view base = "{}") {
    std::string merged;
    std::string error;
    if (!MergeThemeClientSettingsOverride(theme, dir_ / "appStorage.json", dir_ / "default.json", base, &merged,
                                          &error)) {
      return {};
    }
    const nlohmann::json flags = nlohmann::json::parse(merged);
    return nlohmann::json::parse(flags.value(std::string(kAppPolicyOverrideFlag), std::string("null")));
  }

  fs::path dir_;
};

TEST_F(RobloxThemeTest, TheCachedPolicyCarriesTheTheme) {
  CachePolicy({{"ForceTheme", ""}, {"Source", "cache"}});
  const nlohmann::json policy = Policy("dark");
  EXPECT_EQ(policy.value("ForceTheme", ""), "dark");
  EXPECT_EQ(policy.value("Source", ""), "cache");
}

TEST_F(RobloxThemeTest, TheBundlesPolicyStandsInBeforeTheClientCachesOne) {
  const nlohmann::json policy = Policy("light");
  EXPECT_EQ(policy.value("ForceTheme", ""), "light");
  EXPECT_EQ(policy.value("Source", ""), "default");
}

TEST_F(RobloxThemeTest, AnOverrideFromFflagsJsonIsKept) {
  std::string merged;
  std::string error;
  ASSERT_TRUE(MergeThemeClientSettingsOverride("dark", dir_ / "appStorage.json", dir_ / "default.json",
                                               R"({"FStringAppConfigurationOverrideAppPolicy":"mine"})", &merged,
                                               &error));
  EXPECT_EQ(nlohmann::json::parse(merged).value(std::string(kAppPolicyOverrideFlag), ""), "mine");
}

TEST_F(RobloxThemeTest, OnlyLightAndDarkAreForced) {
  std::string merged;
  std::string error;
  EXPECT_FALSE(
      MergeThemeClientSettingsOverride("system", dir_ / "appStorage.json", dir_ / "default.json", "{}", &merged, &error));
}

TEST_F(RobloxThemeTest, NoPolicyAnywhereIsAnError) {
  fs::remove(dir_ / "default.json");
  EXPECT_TRUE(Policy("dark").is_null());
}

}  // namespace
}  // namespace nightcap::runtime
