// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/vr/runtime_choice.h"

#include <gtest/gtest.h>

#include <set>
#include <string>

#include "nightcap/vr/bindings.h"

namespace nightcap::vr {
namespace {

namespace fs = std::filesystem;

struct Disk {
    std::set<fs::path> files;
    bool operator()(const fs::path& path) const { return files.contains(path); }
};

RuntimeChoice Choose(std::string_view choice, const Disk& disk, std::optional<std::string_view> forced = {}) {
    return ChooseRuntime(choice, forced, "/home/u", "", disk);
}

TEST(VrRuntimeChoiceTest, AutoAndTheEnvironmentLeaveItToTheLoader) {
    EXPECT_TRUE(Choose("auto", {}).manifest.empty());
    EXPECT_TRUE(Choose("auto", {}).error.empty());
    EXPECT_TRUE(Choose("steamvr", {}, "/x/runtime.json").manifest.empty());
    EXPECT_TRUE(Choose("steamvr", {}, "/x/runtime.json").error.empty());
}

TEST(VrRuntimeChoiceTest, NamedRuntimesAreFoundWhereTheyInstall) {
    EXPECT_EQ(Choose("monado", {{"/usr/share/openxr/1/openxr_monado.json"}}).manifest,
              "/usr/share/openxr/1/openxr_monado.json");
    EXPECT_EQ(Choose("steamvr", {{"/home/u/.steam/steam/steamapps/common/SteamVR/steamxr_linux64.json"}}).manifest,
              "/home/u/.steam/steam/steamapps/common/SteamVR/steamxr_linux64.json");
    const fs::path flathub =
        "/home/u/.local/share/flatpak/app/io.github.wivrn.wivrn/current/active/files/share/openxr/1/openxr_wivrn.json";
    EXPECT_EQ(Choose("wivrn", {{flathub}}).manifest, flathub);
    const fs::path in_data_home =
        "/data/flatpak/app/io.github.wivrn.wivrn/current/active/files/share/openxr/1/openxr_wivrn.json";
    EXPECT_EQ(ChooseRuntime("wivrn", {}, "/home/u", "/data", Disk{{in_data_home}}).manifest, in_data_home);
}

// In a Flatpak, XDG_DATA_HOME is the app's own folder, not the host's.
TEST(VrRuntimeChoiceTest, HostInstallsAreFoundFromInsideAFlatpak) {
    const fs::path sandboxed = "/home/u/.var/app/io.github.CoderDayton.nightcap-mac/data";
    const fs::path wivrn =
        "/home/u/.local/share/flatpak/app/io.github.wivrn.wivrn/current/active/files/share/openxr/1/openxr_wivrn.json";
    EXPECT_EQ(ChooseRuntime("wivrn", {}, "/home/u", sandboxed, Disk{{wivrn}}).manifest, wivrn);
    const fs::path steamvr = "/home/u/.local/share/Steam/steamapps/common/SteamVR/steamxr_linux64.json";
    EXPECT_EQ(ChooseRuntime("steamvr", {}, "/home/u", sandboxed, Disk{{steamvr}}).manifest, steamvr);
    const fs::path flatpak_steam =
        "/home/u/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/common/SteamVR/steamxr_linux64.json";
    EXPECT_EQ(Choose("steamvr", {{flatpak_steam}}).manifest, flatpak_steam);
}

TEST(VrRuntimeChoiceTest, AMissingOrRelativeRuntimeIsAnError) {
    EXPECT_NE(Choose("monado", {}).error.find("not installed"), std::string::npos);
    EXPECT_NE(Choose("runtime.json", {}).error.find("absolute path"), std::string::npos);
    EXPECT_NE(Choose("/opt/x.json", {}).error.find("/opt/x.json"), std::string::npos);
    EXPECT_EQ(Choose("/opt/x.json", {{"/opt/x.json"}}).manifest, "/opt/x.json");
}

TEST(VrRuntimeChoiceTest, AutoNeedsAnActiveRuntimeWhereTheLoaderLooks) {
    const RuntimePlaces places{"/home/u", "", "/cfg", "/a:/b"};
    EXPECT_FALSE(MissingRuntime("auto", {}, places, Disk{}).empty());
    for (const char* folder : {"/cfg", "/a", "/b", "/etc"}) {
        const Disk disk{{fs::path(folder) / "openxr/1/active_runtime.json"}};
        EXPECT_EQ(MissingRuntime("auto", {}, places, disk), "") << folder;
    }
    // ~/.config stands in for XDG_CONFIG_HOME only when that is unset.
    const Disk home_config{{"/home/u/.config/openxr/1/active_runtime.json"}};
    EXPECT_FALSE(MissingRuntime("auto", {}, places, home_config).empty());
    EXPECT_EQ(MissingRuntime("auto", {}, {"/home/u", "", "", ""}, home_config), "");
#if defined(__x86_64__)
    EXPECT_EQ(MissingRuntime("auto", {}, places, Disk{{"/cfg/openxr/1/active_runtime.x86_64.json"}}), "");
#endif
    const Disk system{{"/etc/xdg/openxr/1/active_runtime.json"}};
    EXPECT_FALSE(MissingRuntime("", {}, places, system).empty());
    EXPECT_EQ(MissingRuntime("", {}, {"/home/u", "", "", ""}, system), "");
    const Disk installed{{"/usr/share/openxr/1/openxr_monado.json"}};
    EXPECT_EQ(MissingRuntime("auto", {}, places, installed),
              "no OpenXR runtime is active; pick Monado as the OpenXR runtime on the VR page");
}

TEST(VrRuntimeChoiceTest, ANamedOrForcedRuntimeMustBeInstalled) {
    const RuntimePlaces places{"/home/u", "", "", ""};
    const Disk monado{{"/usr/share/openxr/1/openxr_monado.json"}};
    EXPECT_EQ(MissingRuntime("monado", {}, places, monado), "");
    EXPECT_EQ(MissingRuntime("steamvr", {}, places, monado), "the steamvr OpenXR runtime is not installed");
    EXPECT_EQ(MissingRuntime("auto", "/usr/share/openxr/1/openxr_monado.json", places, monado), "");
    EXPECT_EQ(MissingRuntime("monado", "/x/runtime.json", places, monado),
              "no OpenXR runtime manifest at /x/runtime.json");
}

TEST(VrBindingsTest, EveryProfileBindsPosesAndTriggers) {
    for (const Profile& profile : Profiles()) {
        EXPECT_TRUE(profile.path.starts_with("/interaction_profiles/")) << profile.path;
        bool aim = false, trigger = false;
        for (const Binding& binding : profile.bindings) {
            aim |= binding.action == Action::kAimPose && binding.hands == kBoth;
            trigger |= binding.action == Action::kTrigger;
            EXPECT_TRUE(binding.component.starts_with("input/") || binding.component.starts_with("output/"))
                << binding.component;
        }
        EXPECT_TRUE(aim) << profile.path;
        EXPECT_TRUE(trigger) << profile.path;
    }
}

}
}
