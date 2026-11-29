// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/link_handler.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "support/scratch.h"

namespace nightcap::desktop {
namespace {

namespace fs = std::filesystem;

constexpr char kOurs[] = "io.github.CoderDayton.nightcap-mac.desktop";

void put(const fs::path& path, const std::string& text) {
  fs::create_directories(path.parent_path());
  std::ofstream(path, std::ios::binary) << text;
}

std::string slurp(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), {});
}

class LinkHandler : public ::testing::Test {
 protected:
  void SetUp() override {
    user_ = scratch_.path() / "config/mimeapps.list";
    system_ = scratch_.path() / "usr/share/applications/mimeapps.list";
    lookup_ = {user_, system_};
  }

  test_support::ScratchDir scratch_;
  fs::path user_;
  fs::path system_;
  std::vector<fs::path> lookup_;
};

TEST_F(LinkHandler, TheFirstListThatNamesAnAppDecides) {
  EXPECT_EQ(roblox_link_defaults(lookup_).player, "");
  put(system_, "[Default Applications]\nx-scheme-handler/roblox-player=sober.desktop;other.desktop;\n");
  EXPECT_EQ(roblox_link_defaults(lookup_).player, "sober.desktop");
  EXPECT_EQ(roblox_link_defaults(lookup_).deeplink, "");
  put(user_, "[Added Associations]\nx-scheme-handler/roblox-player=kate.desktop;\n"
             "[Default Applications]\nx-scheme-handler/roblox=vinegar.desktop\n");
  EXPECT_EQ(roblox_link_defaults(lookup_).player, "sober.desktop") << "only [Default Applications] counts";
  EXPECT_EQ(roblox_link_defaults(lookup_).deeplink, "vinegar.desktop");
}

TEST_F(LinkHandler, TakingOverPutsUsFirstAndClearingGivesLinksBack) {
  put(user_, "[Added Associations]\ntext/plain=kate.desktop;\n\n[Default Applications]\n"
             "x-scheme-handler/roblox-player=sober.desktop;\ntext/html=firefox.desktop\n");
  ASSERT_TRUE(set_roblox_link_default(user_, kOurs));
  EXPECT_EQ(slurp(user_),
            "[Added Associations]\ntext/plain=kate.desktop;\n\n[Default Applications]\n"
            "x-scheme-handler/roblox=io.github.CoderDayton.nightcap-mac.desktop;\n"
            "x-scheme-handler/roblox-player=io.github.CoderDayton.nightcap-mac.desktop;sober.desktop;\n"
            "text/html=firefox.desktop\n");
  const RobloxLinkDefaults now = roblox_link_defaults(lookup_);
  EXPECT_EQ(now.player, kOurs);
  EXPECT_EQ(now.deeplink, kOurs);

  ASSERT_TRUE(clear_roblox_link_default(user_, kOurs));
  EXPECT_EQ(slurp(user_), "[Added Associations]\ntext/plain=kate.desktop;\n\n[Default Applications]\n"
                          "x-scheme-handler/roblox-player=sober.desktop;\n"
                          "text/html=firefox.desktop\n");
  EXPECT_EQ(roblox_link_defaults(lookup_).player, "sober.desktop");
}

TEST_F(LinkHandler, TakingOverTwiceNamesUsOnce) {
  ASSERT_TRUE(set_roblox_link_default(user_, kOurs));
  ASSERT_TRUE(set_roblox_link_default(user_, kOurs));
  EXPECT_EQ(slurp(user_), "[Default Applications]\n"
                          "x-scheme-handler/roblox-player=io.github.CoderDayton.nightcap-mac.desktop;\n"
                          "x-scheme-handler/roblox=io.github.CoderDayton.nightcap-mac.desktop;\n");
}

TEST_F(LinkHandler, ClearingMatchesAnEntryWrittenWithSpaces) {
  put(user_, "[Default Applications]\nx-scheme-handler/roblox= io.github.CoderDayton.nightcap-mac.desktop ;\n");
  ASSERT_TRUE(clear_roblox_link_default(user_, kOurs));
  EXPECT_EQ(slurp(user_), "[Default Applications]\n");
}

TEST_F(LinkHandler, AppsThatArentInstalledAreSkipped) {
  const fs::path apps = scratch_.path() / "usr/share/applications";
  put(apps / "vinegar.desktop", "[Desktop Entry]\nName=Vinegar\n");
  put(user_, "[Default Applications]\nx-scheme-handler/roblox-player=gone.desktop;vinegar.desktop;\n");
  put(system_, "[Default Applications]\nx-scheme-handler/roblox=gone.desktop;\n");
  const RobloxLinkDefaults now = roblox_link_defaults(lookup_, {apps});
  EXPECT_EQ(now.player, "vinegar.desktop");
  EXPECT_EQ(now.deeplink, "");
  EXPECT_EQ(roblox_link_defaults(lookup_).player, "gone.desktop") << "without folders nothing is checked";
}

TEST_F(LinkHandler, AFileWithoutTheSectionGetsOne) {
  ASSERT_TRUE(set_roblox_link_default(user_, kOurs));
  EXPECT_EQ(slurp(user_), "[Default Applications]\n"
                          "x-scheme-handler/roblox-player=io.github.CoderDayton.nightcap-mac.desktop;\n"
                          "x-scheme-handler/roblox=io.github.CoderDayton.nightcap-mac.desktop;\n");
}

TEST_F(LinkHandler, AnEntrysNameComesFromTheFirstFolderThatHasIt) {
  const fs::path user_apps = scratch_.path() / "data/applications";
  const fs::path system_apps = scratch_.path() / "usr/share/applications";
  put(system_apps / "sober.desktop", "[Desktop Entry]\nName=Sober (system)\n");
  put(user_apps / "sober.desktop", "[Desktop Action play]\nName=Play\n\n[Desktop Entry]\nName[de]=Nüchtern\nName=Sober\n");
  EXPECT_EQ(desktop_entry_name({user_apps, system_apps}, "sober.desktop"), "Sober");
  EXPECT_EQ(desktop_entry_name({user_apps, system_apps}, "missing.desktop"), "");
  EXPECT_EQ(desktop_entry_name({user_apps}, "../sober.desktop"), "") << "an id is a file name, not a path";
}

}
}
