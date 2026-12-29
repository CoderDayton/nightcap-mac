// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/game_shortcut.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "support/scratch.h"

namespace nightcap::desktop {
namespace {

namespace fs = std::filesystem;
using test_support::ReadFile;
using test_support::WriteFile;

constexpr char kNightcap[] = "io.github.CoderDayton.nightcap-mac.desktop";
constexpr char kLink[] = " \"roblox://experiences/start?placeId=7\"\n";

class GameShortcut : public ::testing::Test {
protected:
    void SetUp() override {
        menu_.application_dirs = {root_ / "data/applications", root_ / "usr/share/applications"};
        fs::create_directories(root_ / "Desktop");
        WriteFile(root_ / "cache/place-7.png", "PNG");
    }
    GameShortcutPlaces places(const fs::path& appimage = {}) const {
        return game_shortcut_places(menu_, root_ / "Desktop", root_ / "nightcap", root_ / "opt/bin/nightcap", appimage);
    }
    ShortcutGame game(std::string name = "A Game") const { return {7, std::move(name), root_ / "cache/place-7.png"}; }

    test_support::ScratchDir scratch_;
    fs::path root_ = scratch_.path();
    AppMenuPlaces menu_;
};

TEST_F(GameShortcut, StartsNightcapTheWayTheUsersOwnEntryDoes) {
    WriteFile(menu_.application_dirs[1] / kNightcap, "[Desktop Entry]\nExec=nightcap %u\n");
    ASSERT_TRUE(add_game_shortcut(places(), places().desktop, game()));
    const fs::path file = game_shortcut_file(places().desktop, 7);
    EXPECT_NE(ReadFile(file).find(std::string("\nExec=nightcap") + kLink), std::string::npos) << ReadFile(file);
    EXPECT_EQ(fs::status(file).permissions(), fs::perms::owner_all);

    WriteFile(menu_.application_dirs[0] / kNightcap, "[Desktop Entry]\nExec=/usr/local/bin/vpn-run /opt/nightcap %u\n");
    ASSERT_TRUE(add_game_shortcut(places(), places().applications, game()));
    const std::string entry = ReadFile(game_shortcut_file(places().applications, 7));
    EXPECT_NE(entry.find(std::string("\nExec=/usr/local/bin/vpn-run /opt/nightcap") + kLink), std::string::npos)
        << entry;
    EXPECT_NE(entry.find("\nName=A Game\n"), std::string::npos) << entry;
}

TEST_F(GameShortcut, AGamesNameCannotAddAKey) {
    ASSERT_TRUE(add_game_shortcut(places(), places().desktop, game("Obby\nExec=evil\r\\n[x]")));
    const std::string entry = ReadFile(game_shortcut_file(places().desktop, 7));
    EXPECT_NE(entry.find("\nName=Obby Exec=evil \\\\n[x]\n"), std::string::npos) << entry;
    EXPECT_EQ(entry.find("\nExec=evil"), std::string::npos) << entry;
}

TEST_F(GameShortcut, KeepsItsOwnIconUntilTheLastShortcutGoes) {
    ASSERT_TRUE(add_game_shortcut(places(), places().desktop, game()));
    ASSERT_TRUE(add_game_shortcut(places(), places().applications, game()));
    fs::remove(root_ / "cache/place-7.png");
    const fs::path icon = root_ / "nightcap/shortcuts/place-7.png";
    EXPECT_NE(ReadFile(game_shortcut_file(places().desktop, 7)).find("\nIcon=" + icon.string() + "\n"),
              std::string::npos);

    ASSERT_TRUE(remove_game_shortcut(places(), places().desktop, 7));
    EXPECT_FALSE(fs::exists(game_shortcut_file(places().desktop, 7)));
    EXPECT_EQ(ReadFile(icon), "PNG");
    ASSERT_TRUE(remove_game_shortcut(places(), places().applications, 7));
    EXPECT_FALSE(fs::exists(icon));
}

TEST_F(GameShortcut, FollowsAnAppImageThatMovedAndLeavesTheUsersOwnCommandAlone) {
    ASSERT_TRUE(add_game_shortcut(places(root_ / "Old.AppImage"), places().desktop, game()));
    const fs::path file = game_shortcut_file(places().desktop, 7);
    const GameShortcutPlaces moved = places(root_ / "New.AppImage");
    ASSERT_TRUE(refresh_game_shortcuts(moved));
    const std::string entry = ReadFile(file);
    EXPECT_NE(entry.find("\nExec=\"" + (root_ / "New.AppImage").string() + "\"" + kLink), std::string::npos) << entry;
    EXPECT_EQ(entry.find("Old.AppImage"), std::string::npos) << entry;

    const std::string own = "[Desktop Entry]\nExec=mine\nX-Nightcap-Place=7\nX-Nightcap-Command=old\n";
    WriteFile(file, own);
    ASSERT_TRUE(refresh_game_shortcuts(moved));
    EXPECT_NE(ReadFile(file).find("\nExec=mine\n"), std::string::npos) << ReadFile(file);
}

}
}
