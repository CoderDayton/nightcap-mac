// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch_flags.h"

#include <nlohmann/json.hpp>

#include <utility>

namespace nightcap::run {
namespace {

// Each one is on the client's own allowlist, so it applies as written.
constexpr std::pair<const char*, const char*> kFlags[] = {
    // Left to itself the client picks up to 4x.
    {"FIntDebugForceMSAASamples", "1"},
};

}

std::string AddLaunchFlags(std::string_view json) {
    nlohmann::json flags = nlohmann::json::parse(json, nullptr, false);
    if (!flags.is_object()) return std::string(json);
    for (const auto& [name, value] : kFlags) {
        if (!flags.contains(name)) flags[name] = value;
    }
    return flags.dump();
}

}
