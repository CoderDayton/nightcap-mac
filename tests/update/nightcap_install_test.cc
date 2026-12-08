// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <string>

#include "update/nightcap/install_method.h"

namespace nightcap::update {
namespace {

struct Machine {
    Path executable = "/usr/bin/nightcap-updater";
    std::optional<std::string> appimage;
    bool flatpak = false;
    std::string os_id = "arch";
    std::string os_version_id;
    std::map<std::string, std::string> owners;
    std::set<std::string> programs = {"pkexec"};
    std::set<std::string> writable;

    InstallMethod Detect() const {
        InstallProbe probe;
        probe.executable = executable;
        probe.appimage_variable = appimage;
        probe.flatpak = flatpak;
        probe.os_id = os_id;
        probe.os_version_id = os_version_id;
        probe.owner = [this](std::string_view manager, const Path&) -> std::optional<std::string> {
            const auto it = owners.find(std::string(manager));
            if (it == owners.end()) return std::nullopt;
            return it->second;
        };
        probe.has_program = [this](std::string_view program) {
            return programs.count(std::string(program)) != 0 || owners.count(std::string(program)) != 0;
        };
        probe.writable_regular_file = [this](const Path& file) { return writable.count(file.string()) != 0; };
        return DetectInstallMethod(probe);
    }
};

TEST(NightcapInstallMethod, FlatpakIsUpdatedByFlatpak) {
    Machine machine;
    machine.flatpak = true;
    machine.executable = "/app/bin/nightcap-updater";
    const InstallMethod method = machine.Detect();
    EXPECT_EQ(method.kind, InstallKind::kFlatpak);
    EXPECT_FALSE(method.self_update);
    EXPECT_EQ(method.command, "flatpak update io.github.CoderDayton.nightcap-mac");
}

TEST(NightcapInstallMethod, WritableAppImageUpdatesItself) {
    Machine machine;
    machine.executable = "/tmp/.mount_NightcXYZ/usr/bin/nightcap-updater";
    machine.appimage = "/home/u/Apps/Nightcap-Mac-x86_64.AppImage";
    machine.writable = {"/home/u/Apps/Nightcap-Mac-x86_64.AppImage"};
    const InstallMethod method = machine.Detect();
    EXPECT_EQ(method.kind, InstallKind::kAppImage);
    EXPECT_TRUE(method.self_update);
    EXPECT_EQ(method.appimage, Path("/home/u/Apps/Nightcap-Mac-x86_64.AppImage"));
}

TEST(NightcapInstallMethod, ReadOnlyAppImageSaysWhy) {
    Machine machine;
    machine.executable = "/tmp/.mount_NightcXYZ/usr/bin/nightcap-updater";
    machine.appimage = "/opt/Nightcap-Mac-x86_64.AppImage";
    const InstallMethod method = machine.Detect();
    EXPECT_EQ(method.kind, InstallKind::kAppImage);
    EXPECT_FALSE(method.self_update);
    EXPECT_NE(method.reason.find("/opt/Nightcap-Mac-x86_64.AppImage"), std::string::npos);
}

TEST(NightcapInstallMethod, ArchReleasePackageInstallsThroughPkexec) {
    Machine machine;
    machine.owners = {{"pacman", "nightcap-mac"}};
    const InstallMethod method = machine.Detect();
    EXPECT_EQ(method.kind, InstallKind::kArch);
    EXPECT_EQ(method.package, "nightcap-mac");
    EXPECT_TRUE(method.self_update);
}

TEST(NightcapInstallMethod, AurPackagesStayWithTheAurHelper) {
    for (const char* name : {"nightcap-mac-bin", "nightcap-mac-git"}) {
        Machine machine;
        machine.owners = {{"pacman", name}};
        const InstallMethod method = machine.Detect();
        EXPECT_EQ(method.kind, InstallKind::kArch) << name;
        EXPECT_FALSE(method.self_update) << name;
        EXPECT_NE(method.reason.find(name), std::string::npos) << method.reason;
    }
}

TEST(NightcapInstallMethod, DebAndFedoraRpmInstallThroughPkexec) {
    Machine deb;
    deb.os_id = "ubuntu";
    deb.owners = {{"dpkg", "nightcap-mac"}};
    EXPECT_EQ(deb.Detect().kind, InstallKind::kDeb);
    EXPECT_TRUE(deb.Detect().self_update);

    Machine rpm;
    rpm.os_id = "fedora";
    rpm.os_version_id = "44";
    rpm.owners = {{"rpm", "nightcap-mac"}};
    const InstallMethod method = rpm.Detect();
    EXPECT_EQ(method.kind, InstallKind::kRpm);
    EXPECT_TRUE(method.self_update);
    EXPECT_EQ(method.distro_version, "44");
}

TEST(NightcapInstallMethod, RpmOutsideFedoraIsNotReplaced) {
    Machine machine;
    machine.os_id = "opensuse-tumbleweed";
    machine.owners = {{"rpm", "nightcap-mac"}};
    const InstallMethod method = machine.Detect();
    EXPECT_EQ(method.kind, InstallKind::kRpm);
    EXPECT_FALSE(method.self_update);
}

TEST(NightcapInstallMethod, PackagesNeedPkexec) {
    Machine machine;
    machine.programs.clear();
    machine.owners = {{"pacman", "nightcap-mac"}};
    const InstallMethod method = machine.Detect();
    EXPECT_EQ(method.kind, InstallKind::kArch);
    EXPECT_FALSE(method.self_update);
    EXPECT_NE(method.reason.find("pkexec"), std::string::npos);
}

TEST(NightcapInstallMethod, NixAndSourceBuildsAreNotUpdated) {
    Machine nix;
    nix.executable = "/nix/store/abc-nightcap-mac-0.1.0/bin/nightcap-updater";
    EXPECT_EQ(nix.Detect().kind, InstallKind::kNix);
    EXPECT_FALSE(nix.Detect().self_update);

    Machine opt;
    opt.executable = "/home/u/.local/opt/nightcap/bin/nightcap-updater";
    opt.owners = {{"pacman", "nightcap-mac"}};
    EXPECT_EQ(opt.Detect().kind, InstallKind::kSource);
    EXPECT_FALSE(opt.Detect().self_update);

    Machine unowned;
    EXPECT_EQ(unowned.Detect().kind, InstallKind::kSource);
}

// A program started from another AppImage passes that AppImage's APPIMAGE on; only our own mount counts.
TEST(NightcapInstallMethod, AppImageVariableCountsOnlyFromItsOwnMount) {
    std::error_code error;
    const Path self = std::filesystem::read_symlink("/proc/self/exe", error);
    ASSERT_FALSE(error);
    ::setenv("APPIMAGE", "/home/u/Other.AppImage", 1);
    ::setenv("APPDIR", "/tmp/.mount_Other", 1);
    EXPECT_FALSE(SystemInstallProbe().appimage_variable);
    ::unsetenv("APPDIR");
    EXPECT_FALSE(SystemInstallProbe().appimage_variable);
    ::setenv("APPDIR", (self.parent_path().string() + "/").c_str(), 1);
    EXPECT_EQ(SystemInstallProbe().appimage_variable, std::optional<std::string>("/home/u/Other.AppImage"));
    ::unsetenv("APPIMAGE");
    ::unsetenv("APPDIR");
}

}  // namespace
}  // namespace nightcap::update
