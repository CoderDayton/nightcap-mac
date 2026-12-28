// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::settings {

struct RobloxBuild {
    std::string version_name;
    std::string client_version;

    bool operator==(const RobloxBuild&) const = default;
};

struct RobloxUpdates {
    std::optional<RobloxBuild> installed;
    std::optional<RobloxBuild> latest_seen;
    std::int64_t checked_at = 0;
};

Result<RobloxUpdates> ReadRobloxUpdates(const std::filesystem::path& data_root);

Result<RobloxBuild> CheckLatestRoblox(const std::filesystem::path& updater, std::stop_token stop = {},
                                      std::chrono::milliseconds timeout = std::chrono::seconds(60));

// `nightcap-updater assess`: whether the installed Roblox is missing, current, available (a newer build is
// out) or required (too old to join games). Never downloads.
struct RobloxAssessment {
    std::string state;
    std::string installed;
    std::string newest;
    // Roblox didn't answer; `newest` is the last build seen.
    bool stale = false;
    // The newest build's download, while none is installed.
    std::optional<std::uint64_t> download_bytes;
};

enum class RobloxApp { kPlayer, kStudio };

// Studio is never "required".
Result<RobloxAssessment> AssessInstalledRoblox(const std::filesystem::path& updater, bool online,
                                               std::stop_token stop = {}, RobloxApp app = RobloxApp::kPlayer,
                                               std::chrono::milliseconds timeout = std::chrono::seconds(60));

}
