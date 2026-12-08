// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "thumbnail_flags.h"

#include <nlohmann/json.hpp>

#include <array>
#include <utility>

namespace nightcap::run {
namespace {

// thumbnails.roblox.com/v1/batch allows 5 requests a second per address (x-ratelimit-limit: 5;w=1). A 429
// makes the client hold every queued request to it for Retry-After (5 s) and then fail them, and the
// fetcher never asks again. One batch in flight, started at most 4 times a second, stays under it.
constexpr std::array<std::pair<const char*, const char*>, 2> kFlags = {{
    {"DFIntBatchThumbnailMaxReqests", "1"},
    {"DFIntBatchThumbnailJobRunsPerSecond", "4"},
}};

}

std::string AddThumbnailFlags(std::string_view json) {
    nlohmann::json flags = nlohmann::json::parse(json, nullptr, false);
    if (!flags.is_object()) return std::string(json);
    for (const auto& [name, value] : kFlags) {
        if (!flags.contains(name)) flags[name] = value;
    }
    return flags.dump();
}

std::vector<std::string_view> ThumbnailFlagNames() {
    std::vector<std::string_view> names;
    for (const auto& [name, value] : kFlags) names.emplace_back(name);
    return names;
}

}
