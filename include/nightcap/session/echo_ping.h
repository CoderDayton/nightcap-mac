// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/socket.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "nightcap/session/game_server.h"

namespace nightcap::session {

// The round trip to the game server, from ICMP echoes over an unprivileged ping
// socket. Linux offers that socket to the groups in net.ipv4.ping_group_range.
class EchoPinger {
public:
    static constexpr std::int64_t kEveryUs = 1'000'000;
    static constexpr std::int64_t kStaleUs = 3'000'000;
    static constexpr std::size_t kKept = 5;

    EchoPinger() = default;
    ~EchoPinger();
    EchoPinger(const EchoPinger&) = delete;
    EchoPinger& operator=(const EchoPinger&) = delete;

    // Starts over toward `server`; false when this system does not let users ping.
    bool Target(const Endpoint& server);
    void Clear();
    // Never blocks; replies are timed by the kernel, so a late call costs no accuracy.
    void Tick(std::int64_t now_us);
    // The median of the last few round trips; nothing once replies stop.
    std::optional<int> EstimateMs(std::int64_t now_us) const;

private:
    void Send(std::int64_t now_us);
    void Receive(std::int64_t now_us);

    int fd_ = -1;
    Endpoint::Family family_ = Endpoint::Family::kV4;
    sockaddr_storage peer_{};
    socklen_t peer_length_ = 0;
    std::uint16_t sequence_ = 0;
    std::int64_t sent_at_ = 0;
    std::int64_t heard_at_ = 0;
    std::array<int, kKept> samples_{};
    std::size_t count_ = 0;
    std::size_t next_ = 0;
};

// Steadies a noisy estimate: the median of the last ~2 s of readings, held
// through a gap of up to kHoldUs.
class SteadyPing {
public:
    static constexpr std::size_t kWindow = 8;
    static constexpr std::int64_t kStepUs = 250'000;
    static constexpr std::int64_t kHoldUs = 5'000'000;

    std::optional<int> Feed(std::int64_t now_us, std::optional<int> ms);
    void Reset();

private:
    struct Reading {
        std::int64_t at = 0;
        int ms = 0;
    };

    std::array<Reading, kWindow> readings_{};
    std::size_t count_ = 0;
    std::size_t next_ = 0;
    std::int64_t last_at_ = 0;
};

}
