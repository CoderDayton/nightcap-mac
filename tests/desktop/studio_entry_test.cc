// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/studio_entry.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "support/scratch.h"

namespace nightcap::desktop {
namespace {

namespace fs = std::filesystem;

constexpr char kStudio[] = "io.github.CoderDayton.nightcap-mac-studio.desktop";
constexpr char kPlayer[] = "io.github.CoderDayton.nightcap-mac.desktop";

void put(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string slurp(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

class StudioEntry : public ::testing::Test {
protected:
    void SetUp() override {
        menu_.application_dirs = {user_, system_};
        menu_.studio_entry = user_ / kStudioMenuEntryName;
        menu_.studio_types = root_ / "data/mime/packages/x.appimage.xml";
    }
    StudioEntryPlaces places(bool appimage = false) const {
        return studio_entry_places(menu_, root_ / "opt/bin/nightcap", appimage);
    }

    test_support::ScratchDir scratch_;
    fs::path root_ = scratch_.path();
    fs::path user_ = root_ / "data/applications";
    fs::path system_ = root_ / "usr/share/applications";
    AppMenuPlaces menu_;
};

TEST_F(StudioEntry, StartsNightcapTheWayTheUsersOwnEntryDoes) {
    const fs::path icons = root_ / "opt/icons";
    put(icons / "io.github.CoderDayton.nightcap-mac-studio.svg", "<svg/>");
    put(root_ / "opt/share/mime/packages/io.github.CoderDayton.nightcap-mac-studio.xml", "<mime-info/>");
    put(user_ / kPlayer, "[Desktop Entry]\nExec=/usr/local/bin/vpn-run env A=0 /opt/nightcap %u\nIcon=" +
                             (icons / "io.github.CoderDayton.nightcap-mac.svg").string() +
                             "\n\n[Desktop Action settings]\nExec=other --settings\n");
    EXPECT_FALSE(studio_entry_shown(places()));

    ASSERT_TRUE(show_studio_entry(places(), true));
    EXPECT_TRUE(studio_entry_shown(places()));
    const std::string entry = slurp(user_ / kStudio);
    EXPECT_NE(entry.find("\nExec=/usr/local/bin/vpn-run env A=0 /opt/nightcap --studio %f\n"), std::string::npos)
        << entry;
    EXPECT_NE(entry.find("\nMimeType=application/x-roblox-place;\n"), std::string::npos) << entry;
    EXPECT_NE(entry.find("\nIcon=" + (icons / "io.github.CoderDayton.nightcap-mac-studio.svg").string() + "\n"),
              std::string::npos)
        << entry;
    EXPECT_EQ(slurp(root_ / "data/mime/packages/io.github.CoderDayton.nightcap-mac-studio.xml"), "<mime-info/>");
}

TEST_F(StudioEntry, WithoutOneItStartsTheProgram) {
    ASSERT_TRUE(show_studio_entry(places(), true));
    EXPECT_NE(slurp(user_ / kStudio).find("\nExec=\"" + (root_ / "opt/bin/nightcap").string() + "\" --studio %f\n"),
              std::string::npos);
}

TEST_F(StudioEntry, OffAndOnKeepWhatTheUserWroteInIt) {
    const std::string own = "[Desktop Entry]\nName=Mine\nExec=mine\n\n[Desktop Action x]\nExec=y\n";
    put(user_ / kStudio, own);
    ASSERT_TRUE(show_studio_entry(places(), false));
    EXPECT_FALSE(studio_entry_shown(places()));
    EXPECT_NE(slurp(user_ / kStudio).find("Hidden=true\n"), std::string::npos);
    ASSERT_TRUE(show_studio_entry(places(), true));
    EXPECT_EQ(slurp(user_ / kStudio), own);
}

TEST_F(StudioEntry, APackagesEntryIsHiddenByTheUsersOwn) {
    put(system_ / kStudio, "[Desktop Entry]\nName=Nightcap Studio\n");
    EXPECT_TRUE(studio_entry_shown(places()));
    ASSERT_TRUE(show_studio_entry(places(), false));
    EXPECT_FALSE(studio_entry_shown(places()));
    EXPECT_TRUE(fs::exists(system_ / kStudio));
    ASSERT_TRUE(show_studio_entry(places(), true));
    EXPECT_TRUE(studio_entry_shown(places()));
}

TEST_F(StudioEntry, AnAppImageStartLeavesItHidden) {
    EXPECT_FALSE(show_studio_entry(places(true), true)) << "the AppImage isn't in the app menu yet";
    const fs::path appimage = root_ / "Nightcap.AppImage";
    put(appimage, "ELF");
    menu_.entry = user_ / kAppMenuEntryName;
    menu_.icon = root_ / "data/icons/a.svg";
    menu_.studio_icon = root_ / "data/icons/b.svg";
    menu_.user_link_defaults = root_ / "config/mimeapps.list";
    ASSERT_TRUE(update_app_menu(menu_, appimage, {}, true));
    EXPECT_TRUE(studio_entry_shown(places(true)));

    ASSERT_TRUE(show_studio_entry(places(true), false));
    const auto again = update_app_menu(menu_, appimage, {}, true);
    ASSERT_TRUE(again);
    EXPECT_EQ(again->change, AppMenuChange::kNone);
    EXPECT_FALSE(studio_entry_shown(places(true)));
    ASSERT_TRUE(show_studio_entry(places(true), true));
    EXPECT_TRUE(studio_entry_shown(places(true)));
}

}
}
