// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/frame_rate.h"

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <iterator>
#include <string>

#include "../instance/test_support.h"

namespace nightcap::perf {
namespace {

namespace fs = std::filesystem;
using instance::testing::mode_of;
using instance::testing::put;
using instance::testing::slurp;
using instance::testing::TempDir;

FrameRate fixed(int fps) { return {FrameRate::Mode::kFixed, fps}; }

constexpr FrameRate kDefault{FrameRate::Mode::kClientDefault, 0};
constexpr FrameRate kDisplay{FrameRate::Mode::kDisplay, 0};
constexpr FrameRate kUnlimited{FrameRate::Mode::kUnlimited, 0};

TEST(SavedSettingsCapTest, FixedRatesUseTheNearestMenuCapAtOrAbove) {
  EXPECT_EQ(saved_settings_cap(kDefault), std::nullopt);
  EXPECT_EQ(saved_settings_cap(kDisplay), std::nullopt);
  EXPECT_EQ(saved_settings_cap(fixed(0)), std::nullopt);
  EXPECT_EQ(saved_settings_cap(kUnlimited), kUnlimitedCap);
  EXPECT_EQ(saved_settings_cap(fixed(30)), 60);
  EXPECT_EQ(saved_settings_cap(fixed(60)), 60);
  EXPECT_EQ(saved_settings_cap(fixed(75)), 120);
  EXPECT_EQ(saved_settings_cap(fixed(165)), 165);
  EXPECT_EQ(saved_settings_cap(fixed(240)), 240);
  EXPECT_EQ(saved_settings_cap(fixed(241)), 241);
  EXPECT_EQ(saved_settings_cap(fixed(360)), 360);
}

TEST(MergeFrameRateFlagsTest, EveryModeSetsTheCapFlag) {
  for (const FrameRate& rate : {kDefault, kDisplay, kUnlimited, fixed(300)}) {
    const auto merged = merge_frame_rate_flags(rate, "");
    ASSERT_TRUE(merged) << merged.error().message;
    EXPECT_EQ(*merged, R"({"FFlagGameBasicSettingsFramerateCap5":"True"})");
  }
}

TEST(MergeFrameRateFlagsTest, FixedRatesUpToTheCeilingSetTheSchedulerTarget) {
  auto merged = merge_frame_rate_flags(fixed(144), "{}");
  ASSERT_TRUE(merged) << merged.error().message;
  EXPECT_EQ(*merged, R"({"DFIntTaskSchedulerTargetFps":"144","FFlagGameBasicSettingsFramerateCap5":"True"})");
  merged = merge_frame_rate_flags(fixed(240), "{}");
  ASSERT_TRUE(merged);
  EXPECT_EQ(*merged, R"({"DFIntTaskSchedulerTargetFps":"240","FFlagGameBasicSettingsFramerateCap5":"True"})");
  merged = merge_frame_rate_flags(fixed(241), "{}");
  ASSERT_TRUE(merged);
  EXPECT_EQ(*merged, R"({"FFlagGameBasicSettingsFramerateCap5":"True"})");
}

TEST(MergeFrameRateFlagsTest, RejectsANonPositiveFixedRate) {
  for (int fps : {0, -5}) {
    const auto merged = merge_frame_rate_flags(fixed(fps), "{}");
    ASSERT_FALSE(merged);
    EXPECT_EQ(merged.error().message, "invalid frame-rate policy");
  }
}

TEST(MergeFrameRateFlagsTest, RejectsAnythingButAnObject) {
  for (const char* base : {"[]", "42", "\"text\"", "{", "not json"}) {
    const auto merged = merge_frame_rate_flags(kDefault, base);
    ASSERT_FALSE(merged) << base;
    EXPECT_EQ(merged.error().message, "client-settings overrides must be a JSON object");
  }
}

TEST(MergeFrameRateFlagsTest, AcceptsCommentsAndKeepsOtherKeys) {
  const auto merged = merge_frame_rate_flags(fixed(60),
                                             "{\n"
                                             "  // a note\n"
                                             "  \"FIntOther\": 3, /* block */\n"
                                             "  \"FFlagThing\": \"False\"\n"
                                             "}");
  ASSERT_TRUE(merged) << merged.error().message;
  EXPECT_EQ(*merged,
            R"({"DFIntTaskSchedulerTargetFps":"60","FFlagGameBasicSettingsFramerateCap5":"True",)"
            R"("FFlagThing":"False","FIntOther":3})");
}

TEST(MergeFrameRateFlagsTest, KeepsMatchingValues) {
  const auto merged = merge_frame_rate_flags(
      fixed(90), R"({"FFlagGameBasicSettingsFramerateCap5":"True","DFIntTaskSchedulerTargetFps":"90"})");
  ASSERT_TRUE(merged) << merged.error().message;
  EXPECT_EQ(*merged, R"({"DFIntTaskSchedulerTargetFps":"90","FFlagGameBasicSettingsFramerateCap5":"True"})");
}

TEST(MergeFrameRateFlagsTest, ReportsEachConflict) {
  struct Case {
    FrameRate rate;
    const char* base;
    const char* key;
  };
  const Case cases[] = {
      {kDefault, R"({"FFlagGameBasicSettingsFramerateCap5":"False"})", "FFlagGameBasicSettingsFramerateCap5"},
      {kUnlimited, R"({"FFlagGameBasicSettingsFramerateCap5":true})", "FFlagGameBasicSettingsFramerateCap5"},
      {fixed(60), R"({"DFIntTaskSchedulerTargetFps":"30"})", "DFIntTaskSchedulerTargetFps"},
      {fixed(60), R"({"DFIntTaskSchedulerTargetFps":60})", "DFIntTaskSchedulerTargetFps"},
  };
  for (const Case& test : cases) {
    const auto merged = merge_frame_rate_flags(test.rate, test.base);
    ASSERT_FALSE(merged) << test.base;
    EXPECT_EQ(merged.error().message, std::string("frame-rate policy conflicts with ") + test.key);
  }
}

TEST(MergeFrameRateFlagsTest, OnlyFixedRatesTouchTheSchedulerTarget) {
  const auto merged = merge_frame_rate_flags(kUnlimited, R"({"DFIntTaskSchedulerTargetFps":"30"})");
  ASSERT_TRUE(merged) << merged.error().message;
  EXPECT_EQ(*merged, R"({"DFIntTaskSchedulerTargetFps":"30","FFlagGameBasicSettingsFramerateCap5":"True"})");
}

class SavedSettingsFileTest : public ::testing::Test {
 protected:
  fs::path file() const { return temp_.path() / "GlobalBasicSettings_13.xml"; }
  TempDir temp_;
};

TEST_F(SavedSettingsFileTest, ASymlinkedFileIsWrittenThroughAndStaysALink) {
  const fs::path shared = temp_.path() / "shared.xml";
  put(shared, "<roblox>\n<Properties>\n\t<int name=\"FramerateCap\">9999</int>\n</Properties>\n</roblox>");
  fs::create_symlink(shared, file());
  ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 60));
  EXPECT_TRUE(fs::is_symlink(file()));
  EXPECT_EQ(slurp(shared), "<roblox>\n<Properties>\n\t<int name=\"FramerateCap\">60</int>\n</Properties>\n</roblox>");
}

TEST_F(SavedSettingsFileTest, MissingFileIsLeftAlone) {
  ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 300));
  EXPECT_FALSE(fs::exists(file()));
  EXPECT_EQ(std::distance(fs::directory_iterator(temp_.path()), fs::directory_iterator()), 0);
}

TEST_F(SavedSettingsFileTest, ReplacesTheExistingValueAndKeepsTheRest) {
  const std::string before =
      "<?xml version=\"1.0\"?>\n<roblox>\n<Item class=\"UserGameSettings\">\n<Properties>\n"
      "\t<bool name=\"Fullscreen\">false</bool>\n\t<int name=\"FramerateCap\">60</int>\n"
      "\t<int name=\"GraphicsQuality\">5</int>\n</Properties>\n</Item>\n</roblox>";
  put(file(), before);
  ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 9999));
  std::string expected = before;
  expected.replace(expected.find(">60<") + 1, 2, "9999");
  EXPECT_EQ(slurp(file()), expected);
}

TEST_F(SavedSettingsFileTest, InsertsAsTheFirstPropertyWithLf) {
  put(file(), "<roblox><Properties>\n  <bool name=\"A\">true</bool>\n</Properties></roblox>\n");
  ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 300));
  EXPECT_EQ(slurp(file()),
            "<roblox><Properties>\n  <int name=\"FramerateCap\">300</int>\n  <bool name=\"A\">true</bool>\n"
            "</Properties></roblox>\n");
}

TEST_F(SavedSettingsFileTest, InsertsWithCrLf) {
  put(file(), "<roblox>\r\n<Properties>\r\n\t<bool name=\"A\">true</bool>\r\n</Properties>\r\n</roblox>\r\n");
  ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 300));
  EXPECT_EQ(slurp(file()),
            "<roblox>\r\n<Properties>\r\n\t<int name=\"FramerateCap\">300</int>\r\n\t<bool name=\"A\">true</bool>\r\n"
            "</Properties>\r\n</roblox>\r\n");
}

TEST_F(SavedSettingsFileTest, InsertsWithNoNewline) {
  put(file(), "<roblox><Properties><bool name=\"A\">true</bool></Properties></roblox>");
  ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 300));
  EXPECT_EQ(slurp(file()),
            "<roblox><Properties><int name=\"FramerateCap\">300</int><bool name=\"A\">true</bool></Properties>"
            "</roblox>");
}

TEST_F(SavedSettingsFileTest, InsertsAtTheEndOfTheFile) {
  put(file(), "<Properties>");
  ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 250));
  EXPECT_EQ(slurp(file()), "<Properties><int name=\"FramerateCap\">250</int>");
}

TEST_F(SavedSettingsFileTest, UnclosedElementIsAnError) {
  const std::string before = "<Properties>\n<int name=\"FramerateCap\">60\n</Properties>\n";
  put(file(), before);
  const auto written = write_saved_settings_cap(temp_.path(), 300);
  ASSERT_FALSE(written);
  EXPECT_EQ(written.error().message, "FramerateCap in " + file().string() + " is not closed");
  EXPECT_EQ(slurp(file()), before);
}

TEST_F(SavedSettingsFileTest, MissingPropertiesIsAnError) {
  put(file(), "<roblox></roblox>");
  const auto written = write_saved_settings_cap(temp_.path(), 300);
  ASSERT_FALSE(written);
  EXPECT_EQ(written.error().message, file().string() + " has no Properties section");
}

TEST_F(SavedSettingsFileTest, SameValueIsNotRewritten) {
  put(file(), "<Properties>\n<int name=\"FramerateCap\">300</int>\n</Properties>\n");
  struct stat before {};
  ASSERT_EQ(::stat(file().c_str(), &before), 0);
  ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 300));
  struct stat after {};
  ASSERT_EQ(::stat(file().c_str(), &after), 0);
  EXPECT_EQ(before.st_ino, after.st_ino);
  ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 301));
  ASSERT_EQ(::stat(file().c_str(), &after), 0);
  EXPECT_NE(before.st_ino, after.st_ino);
}

TEST_F(SavedSettingsFileTest, KeepsPermissionBitsAndLeavesNoTempFile) {
  put(file(), "<Properties>\n</Properties>\n");
  fs::permissions(file(), fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read);
  ASSERT_TRUE(write_saved_settings_cap(temp_.path(), 300));
  EXPECT_EQ(mode_of(file()), 0640u);
  EXPECT_EQ(std::distance(fs::directory_iterator(temp_.path()), fs::directory_iterator()), 1);
}

TEST_F(SavedSettingsFileTest, UnreadableFileIsAReadError) {
  fs::create_directory(file());
  const auto written = write_saved_settings_cap(temp_.path(), 300);
  ASSERT_FALSE(written);
  EXPECT_TRUE(written.error().message.starts_with("cannot read " + file().string() + ": "));
}

TEST_F(SavedSettingsFileTest, UnwritableFolderIsAWriteErrorAndLeavesNothing) {
  if (::geteuid() == 0) GTEST_SKIP() << "root ignores folder permissions";
  const std::string before = "<Properties>\n</Properties>\n";
  put(file(), before);
  fs::permissions(temp_.path(), fs::perms::owner_read | fs::perms::owner_exec);
  const auto written = write_saved_settings_cap(temp_.path(), 300);
  fs::permissions(temp_.path(), fs::perms::owner_all);
  ASSERT_FALSE(written);
  EXPECT_TRUE(written.error().message.starts_with("cannot write " + file().string() + ": "));
  EXPECT_EQ(slurp(file()), before);
  EXPECT_EQ(std::distance(fs::directory_iterator(temp_.path()), fs::directory_iterator()), 1);
}

}
}
