// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <netinet/in.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "nightcap/session/game_server.h"

namespace nightcap::session {

// The round trip to the game server's datacentre. Roblox's game servers answer
// nothing but the game, but its STUN servers (RFC 5389, UDP 3478) sit at .65 to
// .79 of the same /24 and answer binding requests.
class StunPinger {
public:
    static constexpr std::uint16_t kPort = 3478;
    static constexpr std::uint8_t kFirst = 65;
    static constexpr std::uint8_t kLast = 79;
    static constexpr std::int64_t kEveryUs = 1'000'000;
    static constexpr std::int64_t kSearchEveryUs = 5'000'000;
    static constexpr std::int64_t kStaleUs = 3'000'000;
    static constexpr std::size_t kKept = 5;

    StunPinger() = default;
    ~StunPinger();
    StunPinger(const StunPinger&) = delete;
    StunPinger& operator=(const StunPinger&) = delete;

    // Starts over beside `server`; false for an IPv6 server or without a socket.
    bool Target(const Endpoint& server);
    // Also searches `block`, a same-city /24 with STUN servers, for a server whose own /24 has none.
    void Sibling(const Endpoint& block);
    void Clear();
    // Never blocks; replies are timed by the kernel, so a late call costs no accuracy.
    void Tick(std::int64_t now_us);
    // The median of the last few round trips; nothing once replies stop.
    std::optional<int> EstimateMs(std::int64_t now_us) const;
    std::optional<Endpoint> Responder() const;

private:
    struct Request {
        std::array<std::uint8_t, 12> id{};
        std::int64_t sent_ns = 0;
    };

    void Send(const sockaddr_in& to);
    void Search(const std::array<std::uint8_t, 4>& block);
    void Receive(std::int64_t now_us);

    int fd_ = -1;
    std::array<std::uint8_t, 4> block_{};
    std::optional<std::array<std::uint8_t, 4>> sibling_;
    std::optional<sockaddr_in> responder_;
    std::array<Request, 32> requests_{};
    std::size_t next_request_ = 0;
    std::uint64_t counter_ = 0;
    std::int64_t searched_at_ = 0;
    std::int64_t sent_at_ = 0;
    std::int64_t heard_at_ = 0;
    std::array<int, kKept> samples_{};
    std::size_t count_ = 0;
    std::size_t next_ = 0;
};

}
