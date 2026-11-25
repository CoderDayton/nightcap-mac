// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/vr/runtime_choice.h"

#include <vector>

namespace nightcap::vr {

namespace fs = std::filesystem;

RuntimeChoice ChooseRuntime(std::string_view choice, std::optional<std::string_view> forced, const fs::path& home,
                            const fs::path& data_home, const std::function<bool(const fs::path&)>& exists) {
  if (forced && !forced->empty()) return {};
  if (choice.empty() || choice == "auto") return {};
  // A Flatpak's XDG_DATA_HOME is its own; the host's stays under home.
  std::vector<fs::path> data_roots = {home / ".local/share"};
  if (!data_home.empty() && data_home != data_roots.front()) data_roots.insert(data_roots.begin(), data_home);
  std::vector<fs::path> candidates;
  if (choice == "steamvr") {
    std::vector<fs::path> steams;
    for (const fs::path& data : data_roots) steams.push_back(data / "Steam");
    steams.push_back(home / ".steam/steam");
    steams.push_back(home / ".var/app/com.valvesoftware.Steam/.local/share/Steam");
    steams.push_back(home / ".var/app/com.valvesoftware.Steam/data/Steam");
    for (const fs::path& steam : steams) candidates.push_back(steam / "steamapps/common/SteamVR/steamxr_linux64.json");
  } else if (choice == "monado") {
    for (const char* root : {"/usr/share", "/usr/local/share"}) {
      candidates.push_back(fs::path(root) / "openxr/1/openxr_monado.json");
    }
  } else if (choice == "wivrn") {
    for (const char* root : {"/usr/share", "/usr/local/share"}) candidates.push_back(fs::path(root) / "openxr/1/openxr_wivrn.json");
    std::vector<fs::path> flatpaks;
    for (const fs::path& data : data_roots) flatpaks.push_back(data / "flatpak");
    flatpaks.push_back("/var/lib/flatpak");
    for (const fs::path& flatpak : flatpaks) {
      candidates.push_back(flatpak / "app/io.github.wivrn.wivrn/current/active/files/share/openxr/1/openxr_wivrn.json");
    }
  } else {
    const fs::path path(choice);
    if (!path.is_absolute()) {
      return {{}, "vr.runtime must be auto, steamvr, monado, wivrn or an absolute path: " + std::string(choice)};
    }
    if (!exists(path)) return {{}, "no OpenXR runtime manifest at " + path.string()};
    return {path, {}};
  }
  for (const fs::path& candidate : candidates) {
    if (exists(candidate)) return {candidate, {}};
  }
  return {{}, "the " + std::string(choice) + " OpenXR runtime is not installed"};
}

}
