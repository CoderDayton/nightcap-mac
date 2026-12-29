// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/app_menu.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "nightcap/desktop/link_handler.h"
#include "support/environment.h"
#include "support/scratch.h"

namespace nightcap::desktop {
namespace {

namespace fs = std::filesystem;
using test_support::MapEnvironment;

void put(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string slurp(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

class AppMenu : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = scratch_.path();
        appimage_ = root_ / "Apps" / "Nightcap Mac.AppImage";
        put(appimage_, "ELF");
        app_dir_ = root_ / "mount";
        icon_source_ = app_dir_ / "io.github.CoderDayton.nightcap-mac.svg";
        put(icon_source_, "<svg/>");
        places_.entry = root_ / "data/applications" / kAppMenuEntryName;
        places_.icon = root_ / "data/icons/hicolor/scalable/apps/io.github.CoderDayton.nightcap-mac.svg";
        places_.icon_choice = root_ / "nightcap/app-icon";
        places_.asked = root_ / "state/app-menu-asked";
        places_.package_entries = {root_ / "usr/share/applications/io.github.CoderDayton.nightcap-mac.desktop"};
        places_.user_link_defaults = root_ / "config/mimeapps.list";
        places_.link_defaults = {places_.user_link_defaults, system_defaults()};
    }

    fs::path system_defaults() const { return root_ / "usr/share/applications/mimeapps.list"; }

    AppMenuUpdate update(bool wanted, const fs::path& appimage) {
        const auto updated = update_app_menu(places_, appimage, icon_source_, wanted);
        EXPECT_TRUE(updated) << updated.error().message;
        return updated ? *updated : AppMenuUpdate{};
    }
    AppMenuUpdate update(bool wanted) { return update(wanted, appimage_); }

    test_support::ScratchDir scratch_;
    fs::path root_;
    fs::path appimage_;
    fs::path app_dir_;
    fs::path icon_source_;
    AppMenuPlaces places_;
};

TEST_F(AppMenu, AddsAnEntryThatOpensThisAppImageAndRobloxLinks) {
    const AppMenuUpdate added = update(true);
    EXPECT_EQ(added.change, AppMenuChange::kAdded);
    EXPECT_TRUE(added.warnings.empty());
    const std::string entry = slurp(places_.entry);
    const std::string quoted = "\"" + appimage_.string() + "\"";
    EXPECT_NE(entry.find("Exec=" + quoted + " %u\n"), std::string::npos) << entry;
    EXPECT_NE(entry.find("Exec=" + quoted + " --settings\n"), std::string::npos) << entry;
    EXPECT_NE(entry.find("Exec=" + quoted + " --launcher\n"), std::string::npos) << entry;
    EXPECT_NE(entry.find("TryExec=" + appimage_.string() + "\n"), std::string::npos);
    EXPECT_NE(entry.find("MimeType=x-scheme-handler/roblox-player;x-scheme-handler/roblox;"
                         "x-scheme-handler/roblox-studio-auth;x-scheme-handler/roblox-studio;\n"),
              std::string::npos);
    EXPECT_NE(entry.find("Icon=io.github.CoderDayton.nightcap-mac\n"), std::string::npos);
    EXPECT_EQ(slurp(places_.icon), "<svg/>");
    EXPECT_EQ(update(true).change, AppMenuChange::kNone);
}

TEST_F(AppMenu, StudioGetsItsOwnEntryAndIconBesideThePlayers) {
    places_.studio_entry = root_ / "data/applications" / kStudioMenuEntryName;
    places_.studio_icon = root_ / "data/icons/hicolor/scalable/apps/io.github.CoderDayton.nightcap-mac-studio.svg";
    places_.studio_icon_choice = root_ / "nightcap/studio-app-icon";
    places_.studio_types = root_ / "data/mime/packages/io.github.CoderDayton.nightcap-mac-studio.appimage.xml";
    const fs::path types = app_dir_ / "share/mime/packages/io.github.CoderDayton.nightcap-mac-studio.xml";
    put(types, "<mime-info/>");
    put(app_dir_ / "io.github.CoderDayton.nightcap-mac-studio.svg", "<svg studio/>");
    EXPECT_EQ(update(true).change, AppMenuChange::kAdded);
    const std::string entry = slurp(places_.studio_entry);
    const std::string quoted = "\"" + appimage_.string() + "\"";
    EXPECT_NE(entry.find("Name=Nightcap Studio\n"), std::string::npos) << entry;
    EXPECT_NE(entry.find("Exec=" + quoted + " --studio %f\n"), std::string::npos) << entry;
    EXPECT_NE(entry.find("Icon=io.github.CoderDayton.nightcap-mac-studio\n"), std::string::npos) << entry;
    EXPECT_NE(entry.find("StartupWMClass=io.github.CoderDayton.nightcap-mac-studio\n"), std::string::npos) << entry;
    EXPECT_NE(entry.find("MimeType=application/x-roblox-place;\n"), std::string::npos) << entry;
    EXPECT_EQ(slurp(places_.studio_types), "<mime-info/>");
    EXPECT_EQ(slurp(places_.studio_icon), "<svg studio/>");
    EXPECT_EQ(update(true).change, AppMenuChange::kNone);
    put(types, "<mime-info new/>");
    EXPECT_EQ(update(true).change, AppMenuChange::kUpdated);
    EXPECT_EQ(slurp(places_.studio_types), "<mime-info new/>");

    put(places_.studio_icon_choice, "facet");
    EXPECT_EQ(update(false).change, AppMenuChange::kRemoved);
    EXPECT_FALSE(fs::exists(places_.studio_entry));
    EXPECT_FALSE(fs::exists(places_.studio_types));
    EXPECT_TRUE(fs::exists(places_.studio_icon)) << "a chosen icon is Settings' to keep";
}

TEST_F(AppMenu, QuotesPathsTheWayDesktopEntriesNeed) {
    const auto entry = app_menu_entry("/home/u/a \"b\" $c `d` \\e 100%.AppImage");
    ASSERT_TRUE(entry);
    EXPECT_NE(entry->find(R"(Exec="/home/u/a \\"b\\" \\$c \\`d\\` \\\\e 100%%.AppImage" %u)"), std::string::npos)
        << *entry;
    EXPECT_NE(entry->find(R"(TryExec=/home/u/a "b" $c `d` \\e 100%.AppImage)"), std::string::npos) << *entry;
    EXPECT_FALSE(app_menu_entry("/home/u/new\nline.AppImage"));
}

TEST_F(AppMenu, FollowsAMovedAppImage) {
    update(true);
    const fs::path moved = root_ / "Games" / "Nightcap.AppImage";
    put(moved, "ELF");
    fs::remove(appimage_);
    EXPECT_EQ(update(true, moved).change, AppMenuChange::kUpdated);
    EXPECT_NE(slurp(places_.entry).find("TryExec=" + moved.string()), std::string::npos);
}

TEST_F(AppMenu, TurningItOffRemovesTheEntryAndItsIcon) {
    update(true);
    EXPECT_EQ(update(false).change, AppMenuChange::kRemoved);
    EXPECT_FALSE(fs::exists(places_.entry));
    EXPECT_FALSE(fs::exists(places_.icon));
}

TEST_F(AppMenu, AChosenAppIconStaysWithSettings) {
    update(true);
    put(places_.icon_choice, "orchid");
    update(false);
    EXPECT_TRUE(fs::exists(places_.icon));
}

TEST_F(AppMenu, OutsideTheAppImageOnlyAnEntryForADeletedOneGoes) {
    update(true);
    EXPECT_EQ(update(false, {}).change, AppMenuChange::kNone);
    EXPECT_TRUE(fs::exists(places_.entry));
    fs::remove(appimage_);
    EXPECT_EQ(update(false, {}).change, AppMenuChange::kRemoved);
    EXPECT_FALSE(fs::exists(places_.entry));
}

TEST_F(AppMenu, LeavesAnEntryItDidNotWrite) {
    put(places_.entry, "[Desktop Entry]\nName=Mine\n");
    EXPECT_EQ(update(false).change, AppMenuChange::kNone);
    EXPECT_EQ(slurp(places_.entry), "[Desktop Entry]\nName=Mine\n");
}

TEST_F(AppMenu, APackagesEntryMakesThisOneADuplicate) {
    update(true);
    put(places_.package_entries.front(), "[Desktop Entry]\n");
    EXPECT_EQ(update(true).change, AppMenuChange::kRemoved);
    EXPECT_FALSE(fs::exists(places_.entry));
    EXPECT_EQ(update(true).change, AppMenuChange::kNone);
    EXPECT_FALSE(fs::exists(places_.entry));
}

TEST_F(AppMenu, TakesRobloxLinksOnlyWhenNothingElseDoes) {
    put(system_defaults(), "[Default Applications]\nx-scheme-handler/roblox=org.vinegarhq.Sober.desktop\n");
    put(places_.user_link_defaults, "[Added Associations]\ntext/plain=kate.desktop;\n");
    const AppMenuUpdate added = update(true);
    EXPECT_TRUE(added.took_links);
    EXPECT_EQ(slurp(places_.user_link_defaults),
              std::string("[Added Associations]\ntext/plain=kate.desktop;\n\n[Default Applications]\n"
                          "x-scheme-handler/roblox-player=") +
                  kAppMenuEntryName + "\n");
    EXPECT_FALSE(update(true).took_links);
}

TEST_F(AppMenu, GivesRobloxLinksBackWithTheEntry) {
    put(places_.user_link_defaults, "[Default Applications]\nx-scheme-handler/roblox=other.desktop;\n");
    update(true);
    update(false);
    EXPECT_EQ(slurp(places_.user_link_defaults), "[Default Applications]\nx-scheme-handler/roblox=other.desktop;\n");
}

TEST_F(AppMenu, AnUnreadableIconStillLeavesAnEntry) {
    icon_source_ = root_ / "missing.svg";
    const AppMenuUpdate added = update(true);
    EXPECT_EQ(added.change, AppMenuChange::kAdded);
    ASSERT_EQ(added.warnings.size(), 1u);
    EXPECT_NE(added.warnings.front().find("missing.svg"), std::string::npos);
    EXPECT_TRUE(fs::exists(places_.entry));
}

TEST_F(AppMenu, AsksOnceOnlyFromAnAppImageWithoutAPackage) {
    EXPECT_FALSE(should_ask_for_app_menu(places_, {}, false));
    EXPECT_FALSE(should_ask_for_app_menu(places_, appimage_, true));
    EXPECT_TRUE(should_ask_for_app_menu(places_, appimage_, false));
    ASSERT_TRUE(note_app_menu_asked(places_));
    EXPECT_FALSE(should_ask_for_app_menu(places_, appimage_, false));
    fs::remove(places_.asked);
    put(places_.package_entries.front(), "[Desktop Entry]\n");
    EXPECT_FALSE(should_ask_for_app_menu(places_, appimage_, false));
}

TEST_F(AppMenu, PlacesSkipTheAppImagesOwnFolders) {
    const MapEnvironment environment(
        {{"HOME", root_.string()},
         {"XDG_DATA_HOME", (root_ / "data").string()},
         {"XDG_CONFIG_HOME", (root_ / "config").string()},
         {"XDG_STATE_HOME", (root_ / "state").string()},
         {"XDG_CURRENT_DESKTOP", "KDE"},
         {"XDG_CONFIG_DIRS", "/etc/xdg"},
         {"APPDIR", app_dir_.string()},
         {"APPIMAGE", appimage_.string()},
         {"XDG_DATA_DIRS", (app_dir_ / "share").string() + ":/usr/share"}});
    const AppMenuPlaces places = app_menu_places(environment, runtime::Paths::FromEnvironment(environment));
    EXPECT_EQ(places.entry, root_ / "data/applications" / kAppMenuEntryName);
    ASSERT_EQ(places.package_entries.size(), 2u);
    EXPECT_EQ(places.package_entries[1],
              fs::path("/usr/share/applications/io.github.CoderDayton.nightcap-mac.desktop"));
    EXPECT_EQ(places.user_link_defaults, root_ / "config/mimeapps.list");
    const std::vector<fs::path> expected{
        root_ / "config/kde-mimeapps.list",
        root_ / "config/mimeapps.list",
        "/etc/xdg/kde-mimeapps.list",
        "/etc/xdg/mimeapps.list",
        root_ / "data/applications/kde-mimeapps.list",
        root_ / "data/applications/mimeapps.list",
        "/usr/share/applications/kde-mimeapps.list",
        "/usr/share/applications/mimeapps.list"};
    EXPECT_EQ(places.link_defaults, expected);
    EXPECT_EQ(running_appimage(environment), appimage_);
    EXPECT_EQ(appimage_icon(environment), icon_source_);
    EXPECT_EQ(running_appimage(MapEnvironment({{"APPIMAGE", "relative.AppImage"}})), fs::path());
}

class DesktopSetupTest : public AppMenu {
protected:
    void SetUp() override {
        AppMenu::SetUp();
        places_.application_dirs = {root_ / "data/applications", root_ / "usr/share/applications"};
    }

    Result<DesktopSetupResult> setup(DesktopSetup what, const fs::path& appimage, bool saves = true) {
        return set_up_desktop(places_, appimage, icon_source_, what, [&] {
            ++saved_;
            return saves;
        });
    }

    std::string links_open() const {
        const RobloxLinkDefaults now = roblox_link_defaults(places_.link_defaults, places_.application_dirs);
        return now.player == now.deeplink ? now.player : now.player + "|" + now.deeplink;
    }

    int saved_ = 0;
};

TEST_F(DesktopSetupTest, AnAppImageGetsItsEntryAndTakesLinksFromAnotherApp) {
    put(root_ / "usr/share/applications/org.vinegarhq.Sober.desktop", "[Desktop Entry]\n");
    put(system_defaults(),
        "[Default Applications]\nx-scheme-handler/roblox-player=org.vinegarhq.Sober.desktop\n"
        "x-scheme-handler/roblox=org.vinegarhq.Sober.desktop\n");
    const auto done = setup({.app_menu = true, .roblox_links = true}, appimage_);
    ASSERT_TRUE(done) << done.error().message;
    EXPECT_EQ(saved_, 1) << "the choice must outlast this run, or the next start removes the entry";
    EXPECT_EQ(done->change, AppMenuChange::kAdded);
    EXPECT_TRUE(fs::exists(places_.entry));
    EXPECT_TRUE(fs::exists(places_.asked));
    EXPECT_EQ(links_open(), kAppMenuEntryName);
}

TEST_F(DesktopSetupTest, LinksAloneStillNeedTheAppImagesEntry) {
    const auto done = setup({.roblox_links = true}, appimage_);
    ASSERT_TRUE(done) << done.error().message;
    EXPECT_EQ(saved_, 1);
    EXPECT_EQ(links_open(), kAppMenuEntryName);
}

TEST_F(DesktopSetupTest, APackageUsesItsOwnEntry) {
    put(places_.package_entries.front(), "[Desktop Entry]\n");
    const auto done = setup({.app_menu = true, .roblox_links = true}, {});
    ASSERT_TRUE(done) << done.error().message;
    EXPECT_EQ(saved_, 0);
    EXPECT_FALSE(fs::exists(places_.entry));
    EXPECT_EQ(links_open(), "io.github.CoderDayton.nightcap-mac.desktop");
}

TEST_F(DesktopSetupTest, FailsWithoutAnEntryOrAnUnsavedChoice) {
    EXPECT_FALSE(setup({.app_menu = true}, {}));
    EXPECT_FALSE(setup({.roblox_links = true}, {}));
    EXPECT_FALSE(setup({.app_menu = true}, appimage_, false));
    EXPECT_FALSE(fs::exists(places_.entry));
    EXPECT_EQ(links_open(), "");
}

TEST_F(DesktopSetupTest, ReportsAListThatStillPicksAnotherApp) {
    put(root_ / "usr/share/applications/org.vinegarhq.Sober.desktop", "[Desktop Entry]\n");
    places_.link_defaults.insert(places_.link_defaults.begin(), root_ / "config/kde-mimeapps.list");
    put(places_.link_defaults.front(),
        "[Default Applications]\nx-scheme-handler/roblox-player=org.vinegarhq.Sober.desktop\n");
    put(places_.package_entries.front(), "[Desktop Entry]\n");
    const auto done = setup({.roblox_links = true}, {});
    ASSERT_FALSE(done);
    EXPECT_NE(done.error().message.find("kde-mimeapps.list"), std::string::npos) << done.error().message;
}

TEST_F(AppMenu, FindsTheIconAsDirIconToo) {
    fs::remove(icon_source_);
    put(app_dir_ / ".DirIcon", "<?xml version=\"1.0\"?><svg/>");
    EXPECT_EQ(appimage_icon(MapEnvironment({{"APPDIR", app_dir_.string()}})), app_dir_ / ".DirIcon");
    put(app_dir_ / ".DirIcon", "\x89PNG");
    EXPECT_EQ(appimage_icon(MapEnvironment({{"APPDIR", app_dir_.string()}})), fs::path());
}

}
}
