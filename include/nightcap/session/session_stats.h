// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "nightcap/config/settings.h"
#include "nightcap/session/client_log.h"
#include "nightcap/session/game_server.h"

namespace nightcap::session {

struct StatsView {
    bool in_game = false;
    bool popup = false;
    std::string place;
    bool hud = false;
    int fps = -1;
    int ping = -1;
    std::optional<std::string> log_line;
};

struct Join {
    std::uint64_t generation = 0;
    Endpoint server;
};

class SessionStats {
public:
    using Clock = std::function<std::int64_t()>;

    static constexpr std::int64_t kNoticeUs = 6'000'000;
    static constexpr std::int64_t kLatePlaceUs = 20'000'000;
    static constexpr std::int64_t kSilentUs = 10'000'000;
    static constexpr std::int64_t kLogEveryUs = 30'000'000;

    explicit SessionStats(Clock clock);

    std::optional<Join> OnGameEvent(const GameEvent& event);
    bool OnPlace(std::uint64_t generation, const std::string& place);
    void OnFrames(std::uint64_t presented, int interval_ms);
    void OnPing(std::optional<int> ms);
    void OnPacket();

    // From an earlier run, until this one joins a server.
    void SetLastPlace(const std::string& place);

    // While `editing`, whatever is switched on shows. Outside a game that is the last server's place and ping.
    StatsView View(const config::OverlaySettings& settings, bool editing = false);

    std::uint64_t generation() const { return generation_; }
    const std::optional<Endpoint>& server() const { return server_; }
    bool waiting_for_place() const { return armed_; }
    std::int64_t now() const { return clock_(); }

private:
    bool InGame(std::int64_t now) const;

    Clock clock_;
    std::uint64_t generation_ = 0;
    std::optional<Endpoint> server_;
    bool in_game_ = false;
    std::int64_t joined_at_ = 0;
    std::int64_t last_packet_ = 0;
    bool armed_ = false;
    std::string place_;
    std::int64_t popup_until_ = 0;
    std::uint64_t frames_base_ = 0;
    std::int64_t frames_at_ = 0;
    bool frames_started_ = false;
    int fps_ = -1;
    std::optional<int> ping_;
    int last_ping_ = -1;
    int shown_ping_ = -1;
    std::int64_t ping_shown_at_ = 0;
    std::int64_t logged_at_ = 0;
};

}
