// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SESSION_CLIENT_LOG_H_
#define NIGHTCAP_SESSION_CLIENT_LOG_H_

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace nightcap::session {

struct GameEvent {
    enum class Kind {
        kJoinRequest,
        kJoining,
        kServer,
        kPlaying,
        kLeft,
        kJoinFailed,
    };
    Kind kind = Kind::kJoining;
    std::int64_t place_id = 0;
    std::string job_id{};
    std::string address{};
    std::uint16_t port = 0;
    std::uint32_t datacenter = 0;  // A kServer join's DatacenterId; 0 when Roblox did not log one.
    bool public_server = false;
    std::string join_type{};
    // A private or reserved join's codes, which a rejoin link repeats; kept only when link-safe.
    std::string access_code{};
    std::string link_code{};
    std::string reason{};
    double join_seconds = 0;
    // A kLeft from leaveUGCGameInternal, which only the player leaving logs. A replication disconnect alone can be
    // a teleport's.
    bool by_player = false;
};

std::optional<GameEvent> ParseGameEvent(std::string_view line);
// The player left the game, rather than a teleport moving them: what window.close_on_leave acts on.
bool PlayerLeft(const GameEvent& event);
// Roblox logs "Transport selection: ... DatacenterId=26620" one line before the server line.
std::optional<std::uint32_t> ParseDatacenterId(std::string_view line);
// "  [server-info] joined server=203.0.113.x:52902 datacenter=26620", or datacenter=unknown.
std::string DescribeServerJoin(const GameEvent& server);

// ParseGameEvent across lines. A teleport logs the old server's replication
// disconnect either just before "Teleported." or after the next server's join;
// only the second is swallowed, so later disconnects still count as leaving.
class GameEventReader {
public:
    std::optional<GameEvent> Read(std::string_view line);

private:
    bool teleported_ = false;
    bool joined_since_teleport_ = false;
    bool after_disconnect_ = false;
    std::uint32_t pending_datacenter_ = 0;
};

// After a failed join to one server (it closed), the link that joins its place on any server.
std::optional<std::string> PlaceLinkAfterFailedJoin(const GameEvent& request);

class ClientLogTail final {
public:
    ClientLogTail() = default;
    ~ClientLogTail();
    ClientLogTail(const ClientLogTail&) = delete;
    ClientLogTail& operator=(const ClientLogTail&) = delete;

    bool Start(std::filesystem::path folder, std::function<void(std::string_view)> on_line, std::string* error);
    void Stop();

    void PrepareForTesting(std::filesystem::path folder, std::function<void(std::string_view)> on_line);
    void PollForTesting() { Poll(); }

private:
    void Run();
    void Poll();

    std::filesystem::path folder_;
    std::function<void(std::string_view)> on_line_;
    std::filesystem::file_time_type started_;
    std::filesystem::path file_;
    std::uintmax_t offset_ = 0;
    std::map<std::filesystem::path, std::uintmax_t> offsets_;
    std::string partial_;
    std::atomic<bool> stop_{false};
    std::thread worker_;
    bool running_ = false;
};

}

#endif
