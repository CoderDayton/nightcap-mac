// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch_flags.h"

#include <nlohmann/json.hpp>

namespace nightcap::run {
namespace {

struct LaunchFlag {
    const char* name;
    const char* value;
    // The client applies it on its own, without the client settings patch.
    bool applied_by_client = false;
};

constexpr LaunchFlag kFlags[] = {
    // The client counts any build but Roblox's latest as out of date and stops
    // Play at "Update Required". This keeps it playable while Nightcap holds it
    // on a build whose successor failed the test launches. The client registers
    // only one of the two kinds.
    {"FStringDebugAppUpdateStatus", "NotAvailable"},
    {"DFStringDebugAppUpdateStatus", "NotAvailable"},
    // thumbnails.roblox.com/v1/batch answers more than 5 requests a second from
    // one address with 429, and the client then fails every queued thumbnail
    // without asking again. Its default is 2 in flight, started up to 60 times a second.
    {"DFIntBatchThumbnailMaxReqests", "1"},
    {"DFIntBatchThumbnailJobRunsPerSecond", "4"},
    // Left to itself the client picks up to 4x.
    {"FIntDebugForceMSAASamples", "1", true},
};

}

std::string AddLaunchFlags(std::string_view json) {
    nlohmann::json flags = nlohmann::json::parse(json, nullptr, false);
    if (!flags.is_object()) return std::string(json);
    for (const LaunchFlag& flag : kFlags) {
        if (!flags.contains(flag.name)) flags[flag.name] = flag.value;
    }
    return flags.dump();
}

std::vector<std::string_view> LaunchFlagNames() {
    std::vector<std::string_view> names;
    for (const LaunchFlag& flag : kFlags) {
        if (!flag.applied_by_client) names.emplace_back(flag.name);
    }
    return names;
}

}
