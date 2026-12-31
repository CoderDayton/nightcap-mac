// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/launch_flags.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <utility>

namespace nightcap::run {

namespace {

constexpr std::pair<const char*, const char*> kStudioFlags[] = {
    // Studio's previous-session check can truncate this session's own memory-profile file while a worker
    // writes through its mapping, which kills Studio at startup with SIGBUS.
    {"FIntMmapForMemProfStorageThrottle", "0"},
    // File, Edit and View otherwise go to the macOS menu bar, which nothing here shows.
    {"FFlagDebugForceSystemMenuToShowOnMac", "True"},
    // Roblox's servers set this for each user; without it that menu bar is empty.
    {"FFlagEnableLuauSystemMenu2", "True"},
    // 2 is the temporary directory, which is Studio's own. The index names the files, so both go there; left alone,
    // the index is in ~/Library/Roblox, where the Player has its own.
    {"FIntRbxStorageDBLocation", "2"},
    {"FIntRbxStorageFCLocation", "2"},
};

}

std::string AddLaunchFlags(std::string_view json, bool high_dpi) {
    nlohmann::json flags = nlohmann::json::parse(json, nullptr, false);
    if (!flags.is_object()) return std::string(json);
    // Left to itself the client picks up to 4x.
    flags.emplace("FIntDebugForceMSAASamples", "1");
    // At 2x Roblox halves the 3D resolution unless this flag is set.
    if (high_dpi) flags.emplace("DFFlagDisableDPIScale", "True");
    return flags.dump();
}

std::string StudioLaunchFlags(double display_hz, std::optional<long long> saved_cap, std::optional<int> chosen_cap,
                              bool mac_title_bar, std::string_view user) {
    nlohmann::json flags = nlohmann::json::object();
    for (const auto& [name, value] : kStudioFlags) flags[name] = value;
    // The flag beats the saved cap, whose default is -1.
    const long rate = std::lround(display_hz);
    if (rate > 60 && saved_cap.value_or(-1) <= 0) flags["DFIntTaskSchedulerTargetFps"] = std::to_string(rate);
    if (chosen_cap) flags["DFIntTaskSchedulerTargetFps"] = std::to_string(*chosen_cap);
    // Roblox's servers set this for each user.
    if (mac_title_bar) flags["FFlagStudioCustomWindowChrome5"] = "True";
    const nlohmann::json own = nlohmann::json::parse(user, nullptr, false);
    if (own.is_object()) flags.update(own);
    return flags.dump();
}

}
