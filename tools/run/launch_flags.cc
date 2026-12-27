// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch_flags.h"

#include <nlohmann/json.hpp>

namespace nightcap::run {

std::string AddLaunchFlags(std::string_view json, bool high_dpi) {
    nlohmann::json flags = nlohmann::json::parse(json, nullptr, false);
    if (!flags.is_object()) return std::string(json);
    // Left to itself the client picks up to 4x.
    flags.emplace("FIntDebugForceMSAASamples", "1");
    // At 2x Roblox halves the 3D resolution unless this flag is set.
    if (high_dpi) flags.emplace("DFFlagDisableDPIScale", "True");
    return flags.dump();
}

}
