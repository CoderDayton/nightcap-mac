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
