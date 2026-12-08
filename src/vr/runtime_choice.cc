// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/vr/runtime_choice.h"

#include <ranges>
#include <utility>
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
        for (const fs::path& steam : steams)
            candidates.push_back(steam / "steamapps/common/SteamVR/steamxr_linux64.json");
    } else if (choice == "monado") {
        for (const char* root : {"/usr/share", "/usr/local/share"}) {
            candidates.push_back(fs::path(root) / "openxr/1/openxr_monado.json");
        }
    } else if (choice == "wivrn") {
        for (const char* root : {"/usr/share", "/usr/local/share"})
            candidates.push_back(fs::path(root) / "openxr/1/openxr_wivrn.json");
        std::vector<fs::path> flatpaks;
        for (const fs::path& data : data_roots) flatpaks.push_back(data / "flatpak");
        flatpaks.push_back("/var/lib/flatpak");
        for (const fs::path& flatpak : flatpaks) {
            candidates.push_back(flatpak /
                                 "app/io.github.wivrn.wivrn/current/active/files/share/openxr/1/openxr_wivrn.json");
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

std::string MissingRuntime(std::string_view choice, std::optional<std::string_view> forced, const RuntimePlaces& places,
                           const std::function<bool(const fs::path&)>& exists) {
    if (forced && !forced->empty()) {
        return exists(fs::path(*forced)) ? std::string() : "no OpenXR runtime manifest at " + std::string(*forced);
    }
    if (!choice.empty() && choice != "auto") {
        return ChooseRuntime(choice, forced, places.home, places.data_home, exists).error;
    }
    // The loader reads the active runtime from XDG_CONFIG_HOME (or ~/.config),
    // XDG_CONFIG_DIRS, then /etc.
    std::vector<fs::path> folders;
    if (!places.config_home.empty()) {
        folders.push_back(places.config_home);
    } else if (!places.home.empty()) {
        folders.push_back(places.home / ".config");
    }
    const std::string_view dirs = places.config_dirs.empty() ? std::string_view("/etc/xdg") : places.config_dirs;
    for (const auto part : std::views::split(dirs, ':')) {
        if (!part.empty()) folders.emplace_back(std::string_view(part.begin(), part.end()));
    }
    folders.emplace_back("/etc");
    // Newer loaders try active_runtime.<arch>.json first.
#if defined(__x86_64__)
    constexpr std::string_view kArchName = "openxr/1/active_runtime.x86_64.json";
#elif defined(__aarch64__)
    constexpr std::string_view kArchName = "openxr/1/active_runtime.aarch64.json";
#else
    constexpr std::string_view kArchName;
#endif
    for (const fs::path& folder : folders) {
        if (exists(folder / "openxr/1/active_runtime.json")) return {};
        if (!kArchName.empty() && exists(folder / kArchName)) return {};
    }
    constexpr std::pair<std::string_view, std::string_view> kKnown[] = {
        {"steamvr", "SteamVR"}, {"monado", "Monado"}, {"wivrn", "WiVRn"}};
    for (const auto& [known, name] : kKnown) {
        if (ChooseRuntime(known, {}, places.home, places.data_home, exists).error.empty()) {
            return "no OpenXR runtime is active; pick " + std::string(name) + " as the OpenXR runtime on the VR page";
        }
    }
    return "no OpenXR runtime is set up; install SteamVR, Monado or WiVRn";
}

}
