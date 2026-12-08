// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SESSION_JOIN_LOG_H_
#define NIGHTCAP_SESSION_JOIN_LOG_H_

#include <chrono>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/session/client_log.h"

namespace nightcap::session {

class JoinLog final {
public:
    using Clock = std::chrono::steady_clock;

    void NoteLink(std::string_view origin, Clock::time_point now);
    std::optional<std::string> On(const GameEvent& event, Clock::time_point now);

private:
    struct Join {
        std::int64_t place_id = 0;
        std::string job_id, type, origin, server;
        std::optional<double> seconds;
        bool joined = false, playing = false;
    };

    Join Start(std::string type, Clock::time_point now);
    static std::string Line(const Join& join, std::string_view result, std::string_view reason = {});

    std::mutex lock_;
    std::optional<Join> join_;
    std::string link_;
    Clock::time_point link_time_;
};

}

#endif
