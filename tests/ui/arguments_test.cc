// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/arguments.h"

#include <gtest/gtest.h>

#include <vector>

namespace nightcap::ui {
namespace {

Arguments Parse(std::vector<std::string_view> arguments) { return ParseArguments(arguments); }

TEST(ArgumentsTest, NoArgumentsOpensSettings) {
  const Arguments parsed = Parse({});
  EXPECT_EQ(parsed.mode, Mode::kLauncher);
  EXPECT_EQ(parsed.page, StartPage::kHome);
  EXPECT_FALSE(parsed.is_dialog());
  EXPECT_FALSE(parsed.reads_packets());
}

TEST(ArgumentsTest, OneShotDialogsTakeTextOrPackets) {
  const Arguments with_text = Parse({"--message", "Roblox data is in use."});
  EXPECT_EQ(with_text.mode, Mode::kFailure);
  EXPECT_EQ(with_text.text, "Roblox data is in use.");
  EXPECT_FALSE(with_text.reads_packets());

  const Arguments from_channel = Parse({"--message"});
  EXPECT_EQ(from_channel.mode, Mode::kFailure);
  EXPECT_TRUE(from_channel.reads_packets());

  EXPECT_EQ(Parse({"--warning", ""}).text, "");
  EXPECT_EQ(Parse({"--warning", "Signed out."}).mode, Mode::kWarning);
  EXPECT_TRUE(Parse({"--warning"}).reads_packets());
}

TEST(ArgumentsTest, MonitorsReadPackets) {
  EXPECT_EQ(Parse({"--monitor"}).mode, Mode::kMonitor);
  EXPECT_TRUE(Parse({"--monitor"}).reads_packets());
  EXPECT_EQ(Parse({"--progress-monitor"}).mode, Mode::kProgress);
  EXPECT_TRUE(Parse({"--progress-monitor"}).is_dialog());
  EXPECT_EQ(Parse({"--alert"}).mode, Mode::kAlert);
  EXPECT_TRUE(Parse({"--alert"}).reads_packets());
}

TEST(ArgumentsTest, AnythingElseIsRefused) {
  for (const std::vector<std::string_view>& arguments :
       std::vector<std::vector<std::string_view>>{{"--settings"},
                                                  {"--page"},
                                                  {"--page", "game"},
                                                  {"--page", "home", "x"},
                                                  {"--message", "a", "b"},
                                                  {"--monitor", "x"},
                                                  {"--progress-monitor", "x"},
                                                  {"--alert", "x"},
                                                  {"message"},
                                                  {""}}) {
    EXPECT_EQ(ParseArguments(arguments).mode, Mode::kInvalid) << arguments.front();
  }
}

TEST(ArgumentsTest, PageChoosesWhereTheLauncherOpens) {
  EXPECT_EQ(Parse({"--page", "home"}).page, StartPage::kHome);
  const Arguments settings = Parse({"--page", "settings"});
  EXPECT_EQ(settings.mode, Mode::kLauncher);
  EXPECT_EQ(settings.page, StartPage::kSettings);
  EXPECT_FALSE(settings.is_dialog());
}

TEST(ArgumentsTest, AfterGameOpensHomeOnceTheGameEnds) {
  const Arguments after = Parse({"--after-game"});
  EXPECT_EQ(after.mode, Mode::kLauncher);
  EXPECT_EQ(after.page, StartPage::kHome);
  EXPECT_TRUE(after.after_game);
  EXPECT_FALSE(Parse({"--page", "home"}).after_game);
  EXPECT_EQ(Parse({"--after-game", "x"}).mode, Mode::kInvalid);
}

TEST(ArgumentsTest, ArgvFormSkipsTheProgramName) {
  char program[] = "nightcap_launcher";
  char flag[] = "--warning";
  char text[] = "Sign in again.";
  char* argv[] = {program, flag, text, nullptr};
  const Arguments parsed = ParseArguments(3, argv);
  EXPECT_EQ(parsed.mode, Mode::kWarning);
  EXPECT_EQ(parsed.text, "Sign in again.");
}

}
}
