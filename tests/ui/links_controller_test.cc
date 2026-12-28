// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <QTemporaryDir>

#include <filesystem>
#include <fstream>

#include "bridge/links_controller.h"

namespace nightcap::ui {
namespace {

namespace fs = std::filesystem;

void Put(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

class LinksTest : public ::testing::Test {
protected:
    fs::path Root() const { return fs::path(dir_.path().toStdString()); }
    LinkPlaces Places() const {
        const fs::path user = Root() / "config/mimeapps.list";
        const fs::path system = Root() / "usr/share/applications/mimeapps.list";
        return {
            {user, system},
            user,
            {Root() / "data/applications", Root() / "usr/share/applications"},
            {Root() / "data/applications/nightcap.appimage.desktop",
             Root() / "usr/share/applications/io.github.CoderDayton.nightcap-mac.desktop"}};
    }

    QTemporaryDir dir_;
};

TEST_F(LinksTest, TheSwitchTakesLinksFromAnotherAppAndGivesThemBack) {
    Put(Root() / "usr/share/applications/io.github.CoderDayton.nightcap-mac.desktop",
        "[Desktop Entry]\nName=Nightcap\n");
    Put(Root() / "usr/share/applications/sober.desktop", "[Desktop Entry]\nName=Sober\n");
    Put(Root() / "usr/share/applications/mimeapps.list",
        "[Default "
        "Applications]\nx-scheme-handler/roblox-player=sober.desktop\nx-scheme-handler/roblox=sober.desktop\n");
    LinksController links(Places());
    links.refresh();
    ASSERT_TRUE(links.available());
    EXPECT_FALSE(links.handled());
    EXPECT_EQ(links.other(), "Sober");

    links.set(true);
    EXPECT_TRUE(links.handled());
    EXPECT_EQ(links.other(), "");
    EXPECT_EQ(links.error(), "");

    links.set(false);
    EXPECT_FALSE(links.handled());
    EXPECT_EQ(links.other(), "Sober") << "the system default applies again";
}

TEST_F(LinksTest, StudiosSwitchTakesOnlyItsSignInLinks) {
    Put(Root() / "usr/share/applications/io.github.CoderDayton.nightcap-mac.desktop",
        "[Desktop Entry]\nName=Nightcap\n");
    Put(Root() / "usr/share/applications/vinegar.desktop", "[Desktop Entry]\nName=Vinegar\n");
    Put(Root() / "usr/share/applications/mimeapps.list",
        "[Default Applications]\nx-scheme-handler/roblox-studio-auth=vinegar.desktop\n");
    LinksController player(Places());
    LinksController studio(Places(), nullptr, desktop::LinkKind::kStudioSignIn);
    studio.refresh();
    EXPECT_FALSE(studio.handled());
    EXPECT_EQ(studio.other(), "Vinegar");

    studio.set(true);
    EXPECT_TRUE(studio.handled());
    player.refresh();
    EXPECT_FALSE(player.handled());
    EXPECT_EQ(player.other(), "");
    studio.set(false);
    EXPECT_EQ(studio.other(), "Vinegar");
}

TEST_F(LinksTest, AFlatpakSwitchesTheSharedListAndNamesTheGrantUntilThen) {
    LinkPlaces unshared;
    unshared.install = "flatpak";
    LinksController locked(unshared);
    locked.refresh();
    EXPECT_FALSE(locked.available());
    EXPECT_TRUE(locked.grant().contains("flatpak override --user --filesystem=xdg-config/mimeapps.list "));
    EXPECT_TRUE(LinksController(Places()).grant().isEmpty()) << "only the Flatpak needs it";

    // The host's apps aren't visible in the sandbox, so none is skipped as missing.
    const fs::path shared = Root() / "host/mimeapps.list";
    Put(shared, "[Default Applications]\nx-scheme-handler/roblox-player=org.vinegarhq.Sober.desktop;\n");
    const fs::path ours = Root() / "app/share/applications/io.github.CoderDayton.nightcap-mac.desktop";
    Put(ours, "[Desktop Entry]\nName=Nightcap\n");
    LinksController links({{shared}, shared, {}, {ours}, "flatpak"});
    links.refresh();
    ASSERT_TRUE(links.available());
    EXPECT_EQ(links.other(), "org.vinegarhq.Sober");
    links.set(true);
    EXPECT_TRUE(links.handled());
    EXPECT_EQ(links.error(), "");
    links.set(false);
    EXPECT_FALSE(links.handled());
    EXPECT_EQ(links.other(), "org.vinegarhq.Sober");
}

TEST_F(LinksTest, WithoutAnInstalledEntryThereIsNothingToSwitch) {
    LinksController links(Places());
    links.refresh();
    EXPECT_FALSE(links.available());
    links.set(true);
    EXPECT_FALSE(fs::exists(Root() / "config/mimeapps.list"));
}

TEST_F(LinksTest, AnEntryWithoutANameShowsItsId) {
    Put(Root() / "data/applications/nightcap.appimage.desktop", "[Desktop Entry]\nName=Nightcap\n");
    Put(Root() / "data/applications/vinegar.desktop", "[Desktop Entry]\nType=Application\n");
    Put(Root() / "config/mimeapps.list", "[Default Applications]\nx-scheme-handler/roblox-player=vinegar.desktop\n");
    LinksController links(Places());
    links.refresh();
    EXPECT_EQ(links.other(), "vinegar");
    links.set(true);
    EXPECT_TRUE(links.handled()) << "the AppImage's own entry, listed first, is the one links name";
}

TEST_F(LinksTest, OnlyTheDeepLinkTypeSetStillNamesItsApp) {
    Put(Root() / "data/applications/nightcap.appimage.desktop", "[Desktop Entry]\nName=Nightcap\n");
    Put(Root() / "usr/share/applications/sober.desktop", "[Desktop Entry]\nName=Sober\n");
    Put(Root() / "config/mimeapps.list", "[Default Applications]\nx-scheme-handler/roblox=sober.desktop\n");
    LinksController links(Places());
    links.refresh();
    EXPECT_EQ(links.other(), "Sober");
}

TEST_F(LinksTest, AnAppThatIsGoneDoesNotCount) {
    Put(Root() / "data/applications/nightcap.appimage.desktop", "[Desktop Entry]\nName=Nightcap\n");
    Put(Root() / "config/mimeapps.list", "[Default Applications]\nx-scheme-handler/roblox-player=gone.desktop\n");
    LinksController links(Places());
    links.refresh();
    EXPECT_EQ(links.other(), "");
}

TEST_F(LinksTest, AListReadFirstThatOverridesOursIsReported) {
    Put(Root() / "data/applications/nightcap.appimage.desktop", "[Desktop Entry]\nName=Nightcap\n");
    Put(Root() / "usr/share/applications/sober.desktop", "[Desktop Entry]\nName=Sober\n");
    const fs::path first = Root() / "config/kde-mimeapps.list";
    Put(first,
        "[Default "
        "Applications]\nx-scheme-handler/roblox-player=sober.desktop\nx-scheme-handler/roblox=sober.desktop\n");
    LinkPlaces places = Places();
    places.lookup.insert(places.lookup.begin(), first);
    LinksController links(std::move(places));
    links.refresh();
    links.set(true);
    EXPECT_FALSE(links.handled());
    EXPECT_NE(links.error(), "");
}

TEST_F(LinksTest, NothingIsReadUntilTheCardAsksThenEveryActivationRereads) {
    Put(Root() / "data/applications/nightcap.appimage.desktop", "[Desktop Entry]\nName=Nightcap\n");
    LinksController links(Places());
    links.Recheck();
    EXPECT_FALSE(links.available()) << "a window activation before the card shows reads nothing";
    links.refresh();
    EXPECT_TRUE(links.available());
    Put(Root() / "usr/share/applications/sober.desktop", "[Desktop Entry]\nName=Sober\n");
    Put(Root() / "config/mimeapps.list", "[Default Applications]\nx-scheme-handler/roblox-player=sober.desktop\n");
    links.Recheck();
    EXPECT_EQ(links.other(), "Sober");
}

}
}
