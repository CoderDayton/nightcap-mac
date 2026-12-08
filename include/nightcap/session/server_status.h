// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Whether past public servers still run, from Roblox's public server list
// (games.roblox.com/v1/games/<place>/servers/Public). No sign-in is sent.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::session {

enum class ServerState { kUnknown, kOpen, kClosed };

struct ServerStatus {
    ServerState state = ServerState::kUnknown;
    int playing = 0;
    int max_players = 0;

    friend bool operator==(const ServerStatus&, const ServerStatus&) = default;
};

struct ServerPage {
    std::map<std::string, ServerStatus> servers;
    std::string next_cursor;
    // More pages are listed but the cursor can't go back into a URL.
    bool cursor_unusable = false;
};

// nullopt when the body isn't a server list.
std::optional<ServerPage> ParseServerPage(std::string_view body);

std::string ServerPageUrl(std::int64_t place_id, std::string_view cursor);

using FetchText = std::function<Result<std::string>(const std::string& url, const std::atomic<bool>& cancel)>;

// Busy places list thousands of servers; past `max_pages` of 100 a server not
// yet seen stays unknown rather than closed. Closed means every page was read.
std::map<std::string, ServerStatus> CheckServers(std::int64_t place_id, const std::set<std::string>& job_ids,
                                                 const FetchText& fetch, const std::atomic<bool>& cancel,
                                                 int max_pages = 5);

}
