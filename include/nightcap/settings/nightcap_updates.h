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

// `nightcap-updater check-latest --product nightcap`: this install and the newest Nightcap release.
struct NightcapUpdate {
  std::string installed;
  std::optional<std::string> latest;
  std::string page;
  // appimage, arch, deb, rpm, flatpak, nix or source.
  std::string kind;
  std::string package;
  std::int64_t checked_at = 0;
  bool newer = false;
  bool can_install = false;
  std::string command;
  std::string note;
};

Result<NightcapUpdate> CheckNightcapUpdate(const std::filesystem::path& updater, bool force,
                                           std::stop_token stop = {},
                                           std::chrono::milliseconds timeout = std::chrono::seconds(60));

}
