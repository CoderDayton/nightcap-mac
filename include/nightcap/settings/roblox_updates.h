// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>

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

}
