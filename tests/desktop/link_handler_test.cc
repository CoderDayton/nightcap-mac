// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/link_handler.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "support/environment.h"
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

TEST_F(LinkHandler, JoinLinksStudioLinksAndPlaceFilesAreSwitchedApart) {
    const std::string vinegar = "[Default Applications]\nx-scheme-handler/roblox-studio-auth=vinegar.desktop;\n";
    put(user_, vinegar);
    ASSERT_TRUE(set_roblox_link_default(user_, kOurs));
    EXPECT_EQ(roblox_link_defaults(lookup_).studio_sign_in, "vinegar.desktop") << "join links leave Studio's alone";
    ASSERT_TRUE(clear_roblox_link_default(user_, kOurs));
    EXPECT_EQ(slurp(user_), vinegar);

    ASSERT_TRUE(set_roblox_link_default(user_, kOurs, LinkKind::kStudio));
    EXPECT_EQ(roblox_link_defaults(lookup_).studio_sign_in, kOurs);
    EXPECT_EQ(roblox_link_defaults(lookup_).studio_edit, kOurs);
    EXPECT_EQ(roblox_link_defaults(lookup_).place_files, "");
    EXPECT_EQ(roblox_link_defaults(lookup_).player, "");
    ASSERT_TRUE(clear_roblox_link_default(user_, kOurs, LinkKind::kStudio));
    EXPECT_EQ(slurp(user_), vinegar);

    ASSERT_TRUE(set_roblox_link_default(user_, kOurs, LinkKind::kPlaceFiles));
    EXPECT_EQ(roblox_link_defaults(lookup_).place_files, kOurs);
    EXPECT_EQ(roblox_link_defaults(lookup_).studio_edit, "");
    ASSERT_TRUE(clear_roblox_link_default(user_, kOurs, LinkKind::kPlaceFiles));
    EXPECT_EQ(slurp(user_), vinegar);
}

TEST_F(LinkHandler, TheFirstListThatNamesAnAppDecides) {
    EXPECT_EQ(roblox_link_defaults(lookup_).player, "");
    put(system_, "[Default Applications]\nx-scheme-handler/roblox-player=sober.desktop;other.desktop;\n");
    EXPECT_EQ(roblox_link_defaults(lookup_).player, "sober.desktop");
    EXPECT_EQ(roblox_link_defaults(lookup_).deeplink, "");
    put(user_,
        "[Added Associations]\nx-scheme-handler/roblox-player=kate.desktop;\n"
        "[Default Applications]\nx-scheme-handler/roblox=vinegar.desktop\n");
    EXPECT_EQ(roblox_link_defaults(lookup_).player, "sober.desktop") << "only [Default Applications] counts";
    EXPECT_EQ(roblox_link_defaults(lookup_).deeplink, "vinegar.desktop");
}

TEST_F(LinkHandler, TakingOverPutsUsFirstAndClearingGivesLinksBack) {
    put(user_,
        "[Added Associations]\ntext/plain=kate.desktop;\n\n[Default Applications]\n"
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
    EXPECT_EQ(slurp(user_),
              "[Added Associations]\ntext/plain=kate.desktop;\n\n[Default Applications]\n"
              "x-scheme-handler/roblox-player=sober.desktop;\n"
              "text/html=firefox.desktop\n");
    EXPECT_EQ(roblox_link_defaults(lookup_).player, "sober.desktop");
}

bool can_sandbox() {
    return fs::exists("/usr/bin/bwrap") && std::system("/usr/bin/bwrap --dev-bind / / /bin/true > /dev/null 2>&1") == 0;
}

// The way Flatpak shares one file; the run finds the inside path in NIGHTCAP_TEST_SANDBOX_LIST.
int run_sandboxed(const fs::path& scratch, const fs::path& list, const std::string& test) {
    const fs::path home = scratch / "home";
    fs::create_directories(home);
    const fs::path inside = home / ".config/mimeapps.list";
    const std::string command = "/usr/bin/bwrap --dev-bind / / --tmpfs '" + home.string() + "' --bind '" +
                                list.string() + "' '" + inside.string() + "' --setenv NIGHTCAP_TEST_SANDBOX_LIST '" +
                                inside.string() + "' '" + fs::read_symlink("/proc/self/exe").string() +
                                "' --gtest_filter=LinkHandler." + test + " > /dev/null 2>&1";
    return std::system(command.c_str());
}

// Flatpak mounts a single shared file over its path, and a rename can't replace a mount point.
TEST_F(LinkHandler, AListSharedIntoASandboxIsWrittenInPlace) {
    if (const char* inside = std::getenv("NIGHTCAP_TEST_SANDBOX_LIST")) {
        ASSERT_TRUE(set_roblox_link_default(inside, kOurs));
        return;
    }
    if (!can_sandbox()) GTEST_SKIP() << "needs bwrap that can make a sandbox here";
    put(user_, "[Default Applications]\nx-scheme-handler/roblox-player=sober.desktop;\n");
    ASSERT_EQ(run_sandboxed(scratch_.path(), user_, "AListSharedIntoASandboxIsWrittenInPlace"), 0)
        << "the write inside the sandbox failed";
    EXPECT_EQ(slurp(user_), std::string("[Default Applications]\nx-scheme-handler/roblox=") + kOurs +
                                ";\nx-scheme-handler/roblox-player=" + kOurs + ";sober.desktop;\n");
}

// The desktop saves its list by renaming a new one over it; the sandbox still holds the old, unlinked file.
TEST_F(LinkHandler, ASharedListTheDesktopReplacedIsLeftAlone) {
    if (const char* inside = std::getenv("NIGHTCAP_TEST_SANDBOX_LIST")) {
        const fs::path host = std::getenv("NIGHTCAP_TEST_HOST_LIST");
        put(host.string() + ".new", "[Default Applications]\ntext/html=firefox.desktop\n");
        fs::rename(host.string() + ".new", host);
        const Result<void> written = set_roblox_link_default(inside, kOurs);
        ASSERT_FALSE(written);
        EXPECT_NE(written.error().message.find("restart Nightcap"), std::string::npos) << written.error().message;
        return;
    }
    if (!can_sandbox()) GTEST_SKIP() << "needs bwrap that can make a sandbox here";
    put(user_, "[Default Applications]\n");
    ::setenv("NIGHTCAP_TEST_HOST_LIST", user_.c_str(), 1);
    const int status = run_sandboxed(scratch_.path(), user_, "ASharedListTheDesktopReplacedIsLeftAlone");
    ::unsetenv("NIGHTCAP_TEST_HOST_LIST");
    ASSERT_EQ(status, 0) << "the sandboxed run failed";
    EXPECT_EQ(slurp(user_), "[Default Applications]\ntext/html=firefox.desktop\n") << "the desktop's new list";
}

TEST_F(LinkHandler, AFlatpakFindsTheDesktopsListOnlyOnceItIsShared) {
    const fs::path home = scratch_.path() / "home";
    const fs::path host = scratch_.path() / "host-config";
    const test_support::MapEnvironment sandbox(
        {{"FLATPAK_ID", "io.example.App"}, {"HOST_XDG_CONFIG_HOME", host.string()}});
    EXPECT_EQ(flatpak_shared_link_list(sandbox, home), fs::path()) << "not shared yet";
    put(host / "mimeapps.list", "[Default Applications]\n");
    EXPECT_EQ(flatpak_shared_link_list(sandbox, home), host / "mimeapps.list");
    EXPECT_EQ(flatpak_shared_link_list(test_support::MapEnvironment({{"HOST_XDG_CONFIG_HOME", host.string()}}), home),
              fs::path())
        << "only inside a Flatpak";
    put(home / ".config/mimeapps.list", "[Default Applications]\n");
    EXPECT_EQ(flatpak_shared_link_list(test_support::MapEnvironment({{"FLATPAK_ID", "io.example.App"}}), home),
              home / ".config/mimeapps.list")
        << "older Flatpaks don't name the host's folder";
    const std::string grant = kFlatpakLinksGrant;
    EXPECT_TRUE(grant.starts_with("touch \"${XDG_CONFIG_HOME:-$HOME/.config}/mimeapps.list\" && flatpak override "))
        << "Flatpak shares only a file that exists: " << grant;
    EXPECT_NE(grant.find("--filesystem=xdg-config/mimeapps.list"), std::string::npos);
}

TEST_F(LinkHandler, TakingOverTwiceNamesUsOnce) {
    ASSERT_TRUE(set_roblox_link_default(user_, kOurs));
    ASSERT_TRUE(set_roblox_link_default(user_, kOurs));
    EXPECT_EQ(slurp(user_),
              "[Default Applications]\n"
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
    EXPECT_EQ(slurp(user_),
              "[Default Applications]\n"
              "x-scheme-handler/roblox-player=io.github.CoderDayton.nightcap-mac.desktop;\n"
              "x-scheme-handler/roblox=io.github.CoderDayton.nightcap-mac.desktop;\n");
}

TEST_F(LinkHandler, AnEntrysNameComesFromTheFirstFolderThatHasIt) {
    const fs::path user_apps = scratch_.path() / "data/applications";
    const fs::path system_apps = scratch_.path() / "usr/share/applications";
    put(system_apps / "sober.desktop", "[Desktop Entry]\nName=Sober (system)\n");
    put(user_apps / "sober.desktop",
        "[Desktop Action play]\nName=Play\n\n[Desktop Entry]\nName[de]=Nüchtern\nName=Sober\n");
    EXPECT_EQ(desktop_entry_name({user_apps, system_apps}, "sober.desktop"), "Sober");
    EXPECT_EQ(desktop_entry_name({user_apps, system_apps}, "missing.desktop"), "");
    EXPECT_EQ(desktop_entry_name({user_apps}, "../sober.desktop"), "") << "an id is a file name, not a path";
}

}
}
