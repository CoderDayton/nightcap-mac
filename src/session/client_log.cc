// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/client_log.h"

#include <time.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>
#include <fstream>
#include <system_error>
#include <utility>

#include "nightcap/session/game_server.h"

namespace nightcap::session {
namespace {

namespace fs = std::filesystem;

constexpr std::uintmax_t kMaximumRead = 1 << 20;

std::optional<GameEvent> ParseJoining(std::string_view line) {
    constexpr std::string_view kJoining = "! Joining game '";
    constexpr std::string_view kPlace = "' place ";
    constexpr std::string_view kAt = " at ";
    const std::size_t begin = line.find(kJoining);
    if (begin == std::string_view::npos) return std::nullopt;
    std::string_view rest = line.substr(begin + kJoining.size());
    const std::size_t quote = rest.find(kPlace);
    if (quote == std::string_view::npos || quote == 0) return std::nullopt;
    GameEvent event;
    event.job_id = std::string(rest.substr(0, quote));
    rest.remove_prefix(quote + kPlace.size());
    const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), event.place_id);
    if (error != std::errc() || event.place_id <= 0) return std::nullopt;
    rest.remove_prefix(static_cast<std::size_t>(end - rest.data()));
    if (rest.starts_with(kAt)) {
        rest.remove_prefix(kAt.size());
        event.address = std::string(rest.substr(0, rest.find_first_of(" \r\n")));
    }
    return event;
}

struct JoinMethod {
    std::string_view name;
    std::string_view type;
    bool public_server;
};

constexpr JoinMethod kJoinMethods[] = {
    {"::joinGamePostStandard:", "public", true},
    {"::joinGamePostGameInstance:", "server", true},
    {"::joinGamePostSpecificUser:", "follow", true},
    {"::joinGamePostPlayTogetherGame:", "play-together", true},
    {"::initiateTeleportToPlace:", "teleport", true},
    {"::initiateTeleportToInstance:", "teleport", true},
    {"::joinGamePostPrivateServer:", "private", false},
    {"::joinGamePostReservedServer:", "reserved", false},
    {"::joinGamePostPrivateParty:", "party", false},
    {"::joinGamePostParty:", "party", false},
    {"joinGamePostTeamTest:", "team-test", false},
    {"joinGamePostIsolatedTeamTest:", "team-test", false},
    {"::joinGamePostCrossExpVoice:", "voice", false},
    {"::initiateTeleportToReservedServer:", "teleport-reserved", false},
};

std::int64_t NumberAfter(std::string_view line, std::string_view key) {
    const std::size_t at = line.find(key);
    if (at == std::string_view::npos) return 0;
    std::string_view rest = line.substr(at + key.size());
    while (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
    std::int64_t value = 0;
    const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), value);
    return error == std::errc() && value > 0 ? value : 0;
}

// The JSON body ("accessCode":"x") or a teleport's query (accessCode=x). A value with anything but
// letters, digits, '-' and '_' is dropped, so it can go into a link unescaped.
std::string CodeAfter(std::string_view line, std::string_view key) {
    constexpr std::size_t kCodeMax = 128;
    for (const std::string& form : {"\"" + std::string(key) + "\":\"", std::string(key) + "="}) {
        const std::size_t at = line.find(form);
        if (at == std::string_view::npos) continue;
        const std::string_view rest = line.substr(at + form.size());
        const std::size_t end = rest.find_first_of(form.front() == '"' ? "\"" : "&\r\n ");
        const std::string_view value = rest.substr(0, end);
        const bool safe =
            std::ranges::all_of(value, [](unsigned char c) { return std::isalnum(c) != 0 || c == '-' || c == '_'; });
        if (value.empty() || value.size() > kCodeMax || !safe || (form.front() == '"' && end == std::string_view::npos))
            return {};
        return std::string(value);
    }
    return {};
}

std::optional<GameEvent> ParseJoinRequest(std::string_view line) {
    if (line.find("[FLog::GameJoinUtil]") == std::string_view::npos) return std::nullopt;
    constexpr std::string_view kFailed = "Game join failed.";
    if (const std::size_t failed = line.find(kFailed); failed != std::string_view::npos) {
        constexpr std::string_view kWhy = "Here's why:";
        GameEvent event;
        event.kind = GameEvent::Kind::kJoinFailed;
        std::string_view why = line.substr(failed + kFailed.size());
        if (const std::size_t at = why.find(kWhy); at != std::string_view::npos) {
            why.remove_prefix(at + kWhy.size());
            while (!why.empty() && why.front() == ' ') why.remove_prefix(1);
            while (!why.empty() && (why.back() == '\r' || why.back() == ' ')) why.remove_suffix(1);
            event.reason = std::string(why);
        }
        return event;
    }
    for (const JoinMethod& method : kJoinMethods) {
        if (line.find(method.name) == std::string_view::npos) continue;
        GameEvent event;
        event.kind = GameEvent::Kind::kJoinRequest;
        event.join_type = std::string(method.type);
        event.public_server = method.public_server;
        event.place_id = NumberAfter(line, "\"placeId\":");
        if (!method.public_server) {
            event.access_code = CodeAfter(line, "accessCode");
            event.link_code = CodeAfter(line, "linkCode");
        }
        return event;
    }
    return std::nullopt;
}

}

std::optional<GameEvent> ParseGameEvent(std::string_view line) {
    if (std::optional<GameEvent> request = ParseJoinRequest(line)) return request;
    if (std::optional<GameEvent> joining = ParseJoining(line)) return joining;
    if (const std::optional<GameServerEndpoint> server = ParseGameServerLog(line)) {
        GameEvent event;
        event.kind = GameEvent::Kind::kServer;
        event.address = server->address;
        event.port = server->port;
        return event;
    }
    if (line.find("Report game_join_loadtime") != std::string_view::npos) {
        GameEvent event;
        event.kind = GameEvent::Kind::kPlaying;
        constexpr std::string_view kJoinTime = "join_time:";
        if (const std::size_t at = line.find(kJoinTime); at != std::string_view::npos) {
            const std::string_view rest = line.substr(at + kJoinTime.size());
            double seconds = 0;
            const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), seconds);
            if (error == std::errc() && seconds > 0 && seconds < 3600) event.join_seconds = seconds;
        }
        return event;
    }
    const bool by_player = line.find("leaveUGCGameInternal") != std::string_view::npos;
    if (by_player || line.find("Time to disconnect replication data") != std::string_view::npos) {
        GameEvent event;
        event.kind = GameEvent::Kind::kLeft;
        event.by_player = by_player;
        return event;
    }
    return std::nullopt;
}

bool PlayerLeft(const GameEvent& event) { return event.kind == GameEvent::Kind::kLeft && event.by_player; }

std::optional<std::uint32_t> ParseDatacenterId(std::string_view line) {
    constexpr std::string_view kKey = "DatacenterId=";
    const std::size_t at = line.find(kKey);
    if (at == std::string_view::npos) return std::nullopt;
    const std::string_view digits = line.substr(at + kKey.size());
    std::uint32_t id = 0;
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), id);
    if (error != std::errc() || end == digits.data() || id == 0) return std::nullopt;
    return id;
}

std::string DescribeServerJoin(const GameEvent& server) {
    return "  [server-info] joined server=" + RedactAddress(server.address) + ":" + std::to_string(server.port) +
           " datacenter=" + (server.datacenter != 0 ? std::to_string(server.datacenter) : std::string("unknown"));
}

std::optional<GameEvent> GameEventReader::Read(std::string_view line) {
    if (const std::optional<std::uint32_t> datacenter = ParseDatacenterId(line)) {
        pending_datacenter_ = *datacenter;
        return std::nullopt;
    }
    if (line.find("[FLog::SessionTransitionFSM] Teleported.") != std::string_view::npos) {
        teleported_ = !after_disconnect_;
        joined_since_teleport_ = false;
        return std::nullopt;
    }
    std::optional<GameEvent> event = ParseGameEvent(line);
    if (!event) return event;
    switch (event->kind) {
    case GameEvent::Kind::kJoining:
        joined_since_teleport_ = teleported_;
        after_disconnect_ = false;
        return event;
    case GameEvent::Kind::kPlaying: after_disconnect_ = false; return event;
    case GameEvent::Kind::kJoinFailed: teleported_ = after_disconnect_ = false; return event;
    case GameEvent::Kind::kLeft: {
        const bool disconnect = line.find("Time to disconnect replication data") != std::string_view::npos;
        const bool old_server = disconnect && teleported_ && joined_since_teleport_;
        teleported_ = joined_since_teleport_ = false;
        after_disconnect_ = disconnect && !old_server;
        if (old_server) return std::nullopt;
        return event;
    }
    case GameEvent::Kind::kServer: event->datacenter = std::exchange(pending_datacenter_, 0); return event;
    case GameEvent::Kind::kJoinRequest: return event;
    }
    return event;
}

std::optional<std::string> PlaceLinkAfterFailedJoin(const GameEvent& request) {
    if (request.join_type != "server" || request.place_id <= 0) return std::nullopt;
    return "roblox://experiences/start?placeId=" + std::to_string(request.place_id);
}

ClientLogTail::~ClientLogTail() { Stop(); }

void ClientLogTail::PrepareForTesting(fs::path folder, std::function<void(std::string_view)> on_line) {
    folder_ = std::move(folder);
    on_line_ = std::move(on_line);
    started_ = fs::file_time_type::clock::now() - std::chrono::seconds(1);
}

bool ClientLogTail::Start(fs::path folder, std::function<void(std::string_view)> on_line, std::string* error) {
    if (running_) return true;
    PrepareForTesting(std::move(folder), std::move(on_line));
    stop_ = false;
    try {
        worker_ = std::thread(&ClientLogTail::Run, this);
    } catch (const std::system_error& started) {
        *error = std::string("cannot start the client log reader: ") + started.what();
        return false;
    }
    running_ = true;
    return true;
}

void ClientLogTail::Stop() {
    if (!running_) return;
    stop_ = true;
    worker_.join();
    running_ = false;
}

void ClientLogTail::Run() {
    constexpr timespec kStep{0, 50'000'000};
    while (!stop_) {
        Poll();
        for (int step = 0; step < 5 && !stop_; ++step) nanosleep(&kStep, nullptr);
    }
}

void ClientLogTail::Poll() {
    std::error_code error;
    fs::path newest;
    fs::file_time_type newest_time = started_;
    for (fs::directory_iterator it(folder_, error), end; !error && it != end; it.increment(error)) {
        if (it->path().extension() != ".log" || !it->is_regular_file(error)) continue;
        // Studio's logs share the folder, and only the Player is followed.
        if (it->path().filename().string().find("_Studio_") != std::string::npos) continue;
        const fs::file_time_type written = it->last_write_time(error);
        if (!error && written >= newest_time) {
            newest = it->path();
            newest_time = written;
        }
    }
    if (newest.empty()) return;
    if (newest != file_) {
        if (!file_.empty()) offsets_[file_] = offset_ - partial_.size();
        file_ = newest;
        const auto seen = offsets_.find(file_);
        offset_ = seen != offsets_.end() ? seen->second : 0;
        partial_.clear();
    }
    const std::uintmax_t size = fs::file_size(file_, error);
    if (error) return;
    if (size < offset_) {
        offset_ = 0;
        partial_.clear();
    }
    if (size == offset_) return;
    std::ifstream input(file_, std::ios::binary);
    input.seekg(static_cast<std::streamoff>(offset_));
    std::string chunk(static_cast<std::size_t>(std::min(size - offset_, kMaximumRead)), '\0');
    input.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
    chunk.resize(static_cast<std::size_t>(input.gcount()));
    offset_ += chunk.size();
    partial_ += chunk;
    std::size_t begin = 0;
    for (std::size_t end = partial_.find('\n'); end != std::string::npos; end = partial_.find('\n', begin)) {
        on_line_(std::string_view(partial_).substr(begin, end - begin));
        begin = end + 1;
    }
    partial_.erase(0, begin);
    if (partial_.size() > kMaximumRead) partial_.clear();
}

}
