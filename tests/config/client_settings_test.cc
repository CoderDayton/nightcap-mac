// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/config/client_settings.h"

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace nightcap::config {
namespace {

namespace fs = std::filesystem;

class ClientSettingsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    dir_ = fs::path(::testing::TempDir()) / ("client_settings_" + std::to_string(getpid()));
    fs::remove_all(dir_);
    fs::create_directories(dir_);
  }
  void TearDown() override { fs::remove_all(dir_); }

  fs::path Fflags(const std::string& text) {
    const fs::path file = dir_ / "fflags.json";
    std::ofstream(file) << text;
    return file;
  }

  fs::path dir_;
};

TEST_F(ClientSettingsTest, PassesFflagsJsonThrough) {
  const ClientSettingsJson built = BuildClientSettings(Settings(), Fflags(R"({"FFlagDebugSomething":"True"})"));
  ASSERT_TRUE(built) << built.error;
  EXPECT_EQ(built.from_file, 1u);
  EXPECT_NE(built.json.find(R"("FFlagDebugSomething":"True")"), std::string::npos) << built.json;
}

TEST_F(ClientSettingsTest, AMissingFflagsJsonIsNoFlags) {
  const ClientSettingsJson built = BuildClientSettings(Settings(), dir_ / "fflags.json");
  ASSERT_TRUE(built) << built.error;
  EXPECT_EQ(built.from_file, 0u);
}

TEST_F(ClientSettingsTest, AFixedFrameRateSetsTheSchedulerTarget) {
  Settings settings;
  settings.graphics.frame_rate_limit = {FrameRateLimit::Mode::kFixed, 144};
  const ClientSettingsJson built = BuildClientSettings(settings, dir_ / "fflags.json");
  ASSERT_TRUE(built) << built.error;
  EXPECT_NE(built.json.find(R"("DFIntTaskSchedulerTargetFps":"144")"), std::string::npos) << built.json;
  EXPECT_NE(built.json.find(R"("FFlagGameBasicSettingsFramerateCap5":"True")"), std::string::npos) << built.json;
}

TEST(ToFrameRateTest, MapsEachLimitToThePerfFrameRate) {
  using Limit = FrameRateLimit::Mode;
  using Rate = perf::FrameRate::Mode;
  EXPECT_EQ(ToFrameRate({Limit::kUnmanaged, 0}).mode, Rate::kClientDefault);
  EXPECT_EQ(ToFrameRate({Limit::kDisplay, 0}).mode, Rate::kDisplay);
  EXPECT_EQ(ToFrameRate({Limit::kUnlimited, 0}).mode, Rate::kUnlimited);
  const perf::FrameRate fixed = ToFrameRate({Limit::kFixed, 300});
  EXPECT_EQ(fixed.mode, Rate::kFixed);
  EXPECT_EQ(fixed.fps, 300);
  EXPECT_EQ(perf::saved_settings_cap(fixed), 300);
}

TEST_F(ClientSettingsTest, AFlagThatContradictsTheFrameRateIsAnError) {
  Settings settings;
  settings.graphics.frame_rate_limit = {FrameRateLimit::Mode::kFixed, 144};
  const ClientSettingsJson built =
      BuildClientSettings(settings, Fflags(R"({"DFIntTaskSchedulerTargetFps":"60"})"));
  EXPECT_FALSE(built);
  EXPECT_NE(built.error.find("DFIntTaskSchedulerTargetFps"), std::string::npos) << built.error;
}

TEST_F(ClientSettingsTest, FleasionMakesTheClientTrustItsBundle) {
  Settings settings;
  settings.fleasion.enabled = true;
  const ClientSettingsJson built = BuildClientSettings(settings, dir_ / "fflags.json");
  ASSERT_TRUE(built) << built.error;
  EXPECT_NE(built.json.find(R"("DFFlagHttpUseEmbeddedCaCerts":"False")"), std::string::npos) << built.json;
  EXPECT_EQ(BuildClientSettings(Settings(), dir_ / "fflags.json").json.find("DFFlagHttpUseEmbeddedCaCerts"),
            std::string::npos);
}

TEST_F(ClientSettingsTest, InvalidFflagsJsonIsAnError) {
  const ClientSettingsJson built = BuildClientSettings(Settings(), Fflags("{not json"));
  EXPECT_FALSE(built);
}

TEST_F(ClientSettingsTest, TheFileIsPrivateAndReplacedWhole) {
  const fs::path file = dir_ / "ClientAppSettings.json";
  std::string error;
  ASSERT_TRUE(WriteClientSettingsFile(file, R"({"A":"1"})", &error)) << error;
  ASSERT_TRUE(WriteClientSettingsFile(file, R"({"B":"2"})", &error)) << error;
  std::ifstream in(file);
  EXPECT_EQ(std::string(std::istreambuf_iterator<char>(in), {}), R"({"B":"2"})");
  struct stat info{};
  ASSERT_EQ(::stat(file.c_str(), &info), 0);
  EXPECT_EQ(info.st_mode & 0777, 0600u);
}

}  // namespace
}  // namespace nightcap::config
