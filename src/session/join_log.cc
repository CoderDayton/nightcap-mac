// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/join_log.h"

#include <cstdio>
#include <utility>

#include "nightcap/session/game_server.h"

namespace nightcap::session {
namespace {

constexpr auto kLinkLifetime = std::chrono::seconds(60);
constexpr std::size_t kMaxReasonBytes = 160;

bool from_game(std::string_view type) { return type.starts_with("teleport"); }

std::string clean(std::string_view text) {
    std::string out;
    for (const char c : text.substr(0, kMaxReasonBytes)) {
        const auto byte = static_cast<unsigned char>(c);
        out.push_back(byte < 0x20 || byte == 0x7f ? ' ' : c == '"' ? '\'' : c);
    }
    return out;
}

}

void JoinLog::NoteLink(std::string_view origin, Clock::time_point now) {
    const std::lock_guard guard(lock_);
    link_ = std::string(origin);
    link_time_ = now;
}

JoinLog::Join JoinLog::Start(std::string type, Clock::time_point now) {
    Join join;
    join.type = std::move(type);
    if (from_game(join.type)) {
        join.origin = "game";
    } else if (!link_.empty() && now - link_time_ <= kLinkLifetime) {
        join.origin = std::exchange(link_, {});
    } else {
        link_.clear();
        join.origin = "app";
    }
    return join;
}

std::string JoinLog::Line(const Join& join, std::string_view result, std::string_view reason) {
    std::string line = "[join]";
    if (join.place_id > 0) line += " place_id=" + std::to_string(join.place_id);
    if (!join.job_id.empty()) line += " job_id=" + clean(join.job_id);
    if (!join.type.empty()) line += " type=" + join.type;
    line += " from=" + join.origin;
    line += " result=" + std::string(result);
    if (!reason.empty()) line += " reason=\"" + clean(reason) + "\"";
    if (join.seconds) {
        char seconds[32];
        std::snprintf(seconds, sizeof seconds, " time=%.2fs", *join.seconds);
        line += seconds;
    }
    if (!join.server.empty()) line += " server=" + join.server;
    return line;
}

std::optional<std::string> JoinLog::On(const GameEvent& event, Clock::time_point now) {
    const std::lock_guard guard(lock_);
    using Kind = GameEvent::Kind;
    switch (event.kind) {
    case Kind::kJoinRequest: {
        std::optional<std::string> unfinished;
        if (join_) unfinished = Line(*join_, join_->playing ? "ok" : "no-answer");
        join_ = Start(event.join_type, now);
        join_->place_id = event.place_id;
        return unfinished;
    }
    case Kind::kJoining:
        if (!join_) join_ = Start({}, now);
        join_->joined = true;
        join_->job_id = event.job_id;
        if (event.place_id > 0) join_->place_id = event.place_id;
        return std::nullopt;
    case Kind::kPlaying:
        if (!join_) return std::nullopt;
        join_->playing = true;
        if (event.join_seconds > 0) join_->seconds = event.join_seconds;
        return std::nullopt;
    case Kind::kServer: {
        if (!join_ || !join_->playing) return std::nullopt;
        join_->server = RedactAddress(event.address) + (event.port != 0 ? ":" + std::to_string(event.port) : "");
        std::string line = Line(*join_, "ok");
        join_.reset();
        return line;
    }
    case Kind::kJoinFailed: {
        const Join join = join_ ? *join_ : Start({}, now);
        join_.reset();
        return Line(join, "failed", event.reason);
    }
    case Kind::kLeft: {
        if (!join_ || !join_->joined) return std::nullopt;
        std::string line = Line(*join_, join_->playing ? "ok" : "left-early");
        join_.reset();
        return line;
    }
    }
    return std::nullopt;
}

}
