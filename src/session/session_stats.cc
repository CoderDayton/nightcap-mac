// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/session_stats.h"

#include <cmath>
#include <utility>

namespace nightcap::session {

SessionStats::SessionStats(Clock clock) : clock_(std::move(clock)) {}

std::optional<Join> SessionStats::OnGameEvent(const GameEvent& event) {
    const std::int64_t now = clock_();
    switch (event.kind) {
    case GameEvent::Kind::kServer: {
        const std::optional<Endpoint> server = ParseEndpoint(event.address, event.port);
        if (!server) return std::nullopt;
        server_ = server;
        ++generation_;
        in_game_ = true;
        joined_at_ = now;
        last_packet_ = 0;
        armed_ = true;
        place_.clear();
        popup_until_ = 0;
        ping_.reset();
        last_ping_ = -1;
        shown_ping_ = -1;
        ping_shown_at_ = 0;
        logged_at_ = now;
        return Join{generation_, *server};
    }
    case GameEvent::Kind::kPlaying:
        if (server_) in_game_ = true;
        return std::nullopt;
    case GameEvent::Kind::kLeft:
        in_game_ = false;
        armed_ = false;
        popup_until_ = 0;
        ping_.reset();
        shown_ping_ = -1;
        return std::nullopt;
    case GameEvent::Kind::kJoinRequest:
    case GameEvent::Kind::kJoining:
    case GameEvent::Kind::kJoinFailed: return std::nullopt;
    }
    return std::nullopt;
}

bool SessionStats::OnPlace(std::uint64_t generation, const std::string& place) {
    const std::int64_t now = clock_();
    if (generation != generation_ || !armed_ || !in_game_) return false;
    if (now - joined_at_ > kLatePlaceUs) {
        armed_ = false;
        return false;
    }
    if (place.empty()) return false;
    armed_ = false;
    place_ = place;
    popup_until_ = now + kNoticeUs;
    return true;
}

void SessionStats::OnFrames(std::uint64_t presented, int interval_ms) {
    const std::int64_t now = clock_();
    if (!frames_started_ || presented < frames_base_) {
        frames_started_ = true;
        frames_base_ = presented;
        frames_at_ = now;
        return;
    }
    const std::int64_t elapsed = now - frames_at_;
    if (elapsed < std::int64_t{interval_ms} * 1000) return;
    fps_ = static_cast<int>(
        std::lround(static_cast<double>(presented - frames_base_) * 1e6 / static_cast<double>(elapsed)));
    frames_base_ = presented;
    frames_at_ = now;
}

void SessionStats::OnPing(std::optional<int> ms) {
    ping_ = ms;
    if (ms && in_game_) last_ping_ = *ms;
}

void SessionStats::SetLastPlace(const std::string& place) {
    if (generation_ == 0) place_ = place;
}

void SessionStats::OnPacket() { last_packet_ = clock_(); }

bool SessionStats::InGame(std::int64_t now) const {
    return in_game_ && (last_packet_ == 0 || now - last_packet_ < kSilentUs);
}

StatsView SessionStats::View(const config::OverlaySettings& settings, bool editing) {
    const std::int64_t now = clock_();
    StatsView view;
    view.in_game = InGame(now);
    if (armed_ && now - joined_at_ > kLatePlaceUs) armed_ = false;
    view.popup = settings.location && (editing || (view.in_game && now < popup_until_));
    if (view.popup) view.place = place_.empty() && editing ? "Server location" : place_;
    view.hud = (settings.fps || settings.ping) && (editing || view.in_game);
    if (ping_shown_at_ == 0 || now - ping_shown_at_ >= std::int64_t{settings.update_interval_ms} * 1000 ||
        !ping_ != (shown_ping_ < 0)) {
        shown_ping_ = ping_.value_or(-1);
        ping_shown_at_ = now;
    }
    view.fps = settings.fps ? fps_ : -1;
    view.ping = !settings.ping ? -1 : editing && !view.in_game ? last_ping_ : shown_ping_;
    if (view.in_game && (settings.location || settings.fps || settings.ping) && now - logged_at_ >= kLogEveryUs) {
        logged_at_ = now;
        view.log_line =
            "  [server-info] ping=" + std::to_string(ping_.value_or(-1)) + " ms fps=" + std::to_string(fps_);
    }
    return view;
}

}
