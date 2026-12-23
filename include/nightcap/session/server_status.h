// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Roblox's join service (gamejoin.roblox.com), asked about one past server. It takes the sign-in.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

#include "nightcap/base/result.h"

namespace nightcap::session {

using FetchText = std::function<Result<std::string>(const std::string& url, const std::atomic<bool>& cancel)>;

struct SignedInReply {
    long status = 0;
    std::string body;
    // The x-csrf-token Roblox sends with a 403, for the one retry it allows.
    std::string csrf_token;
};
using PostSignedIn = std::function<Result<SignedInReply>(
    const std::string& url, const std::string& body, const std::string& csrf_token, const std::atomic<bool>& cancel)>;

inline constexpr char kJoinServerUrl[] = "https://gamejoin.roblox.com/v1/join-game-instance";

// True when the server can be joined or queued for. Any other answer, or none, counts as gone.
bool ServerIsUp(std::int64_t place_id, const std::string& job_id, const PostSignedIn& post,
                const std::atomic<bool>& cancel);

}
