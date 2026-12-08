// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/socket.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace nightcap::session {

struct Endpoint {
    enum class Family : std::uint8_t { kV4, kV6 };
    Family family = Family::kV4;
    std::array<std::uint8_t, 16> address{};
    std::uint16_t port = 0;

    std::string AddressText() const;
    std::string RedactedAddress() const;
    std::uint64_t Key() const;

    friend bool operator==(const Endpoint&, const Endpoint&) = default;
};

std::optional<Endpoint> ParseEndpoint(std::string_view address, std::uint16_t port);
std::optional<Endpoint> EndpointFromSockaddr(const sockaddr* peer, socklen_t length);

std::string RedactAddress(std::string_view address);

struct GameServerEndpoint {
    std::string address;
    std::uint16_t port = 0;
    Endpoint endpoint;
};

std::optional<GameServerEndpoint> ParseGameServerLog(std::string_view message);

}
