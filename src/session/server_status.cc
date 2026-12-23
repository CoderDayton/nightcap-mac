// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/server_status.h"

#include <nlohmann/json.hpp>

namespace nightcap::session {

using json = nlohmann::json;

bool ServerIsUp(std::int64_t place_id, const std::string& job_id, const PostSignedIn& post,
                const std::atomic<bool>& cancel) {
    const std::string body =
        json{{"placeId", place_id}, {"gameId", job_id}, {"gameJoinAttemptId", job_id}, {"isTeleport", false}}.dump();
    Result<SignedInReply> reply = post(kJoinServerUrl, body, "", cancel);
    if (reply && reply->status == 403 && !reply->csrf_token.empty()) {
        reply = post(kJoinServerUrl, body, reply->csrf_token, cancel);
    }
    if (!reply) return false;
    const json answer = json::parse(reply->body, nullptr, false);
    const auto status = answer.find("status");
    // 2 lets you in; 6 (full) and 22 (queued) are a running server you wait for.
    return status != answer.end() && (*status == 2 || *status == 6 || *status == 22);
}

}
