// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// The servers you played on, newest first, in <state>/servers.json (0600). The
// game adds one once it starts playing; the launcher fills in names and drops
// closed ones. Both write under a lock and replace the file whole.

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::session {

struct PastServer {
  std::int64_t place_id = 0;
  std::string job_id{};
  bool public_server = false;
  std::int64_t last_played = 0;
  std::string place_name{};
  std::string icon_url{};
  // The file is 0600 because of these codes.
  std::string join_type{};
  std::string access_code{};
  std::string link_code{};

  friend bool operator==(const PastServer&, const PastServer&) = default;
};

using ServerList = std::vector<PastServer>;

std::filesystem::path ServerHistoryFile(const std::filesystem::path& state_root);
ServerList ReadServerHistory(const std::filesystem::path& file);

// Replaces the entry with the same job id (or, without one, the same place) and
// keeps its name and icon when `server` has none; the list is cut to `keep`.
void AddServer(ServerList& list, PastServer server, std::size_t keep);

Result<void> UpdateServerHistory(const std::filesystem::path& file, const std::function<void(ServerList&)>& change);

// A party, voice or team-test join has nothing to repeat: the link opens the place.
std::string RejoinLink(const PastServer& server);
bool CanRejoin(const PastServer& server);

// Only roblox.com and roblox:// links; codes outside [A-Za-z0-9_-] are refused.
std::optional<std::string> JoinLink(std::string_view typed);

}
