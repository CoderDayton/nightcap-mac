// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/game_server.h"

#include <arpa/inet.h>
#include <netinet/in.h>

#include <charconv>
#include <cstdio>
#include <cstring>

namespace nightcap::session {
namespace {

constexpr std::string_view kUdmux = "UDMUX Address = ";
constexpr std::string_view kPort = "Port = ";
constexpr std::size_t kLongestAddress = INET6_ADDRSTRLEN + 2;
constexpr std::array<std::uint8_t, 12> kMappedPrefix = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};

Endpoint FromV6(const std::uint8_t* bytes, std::uint16_t port) {
    Endpoint out;
    out.port = port;
    if (std::memcmp(bytes, kMappedPrefix.data(), kMappedPrefix.size()) == 0) {
        std::memcpy(out.address.data(), bytes + 12, 4);
        return out;
    }
    out.family = Endpoint::Family::kV6;
    std::memcpy(out.address.data(), bytes, 16);
    return out;
}

}

std::optional<Endpoint> ParseEndpoint(std::string_view address, std::uint16_t port) {
    if (address.size() >= 2 && address.front() == '[' && address.back() == ']') {
        address = address.substr(1, address.size() - 2);
    }
    if (address.empty() || address.size() >= INET6_ADDRSTRLEN) return std::nullopt;
    const std::string text(address);
    Endpoint out;
    out.port = port;
    if (inet_pton(AF_INET, text.c_str(), out.address.data()) == 1) return out;
    std::array<std::uint8_t, 16> bytes{};
    if (inet_pton(AF_INET6, text.c_str(), bytes.data()) == 1) return FromV6(bytes.data(), port);
    return std::nullopt;
}

std::optional<Endpoint> EndpointFromSockaddr(const sockaddr* peer, socklen_t length) {
    if (peer == nullptr) return std::nullopt;
    if (peer->sa_family == AF_INET && length >= static_cast<socklen_t>(sizeof(sockaddr_in))) {
        sockaddr_in v4{};
        std::memcpy(&v4, peer, sizeof v4);
        Endpoint out;
        out.port = ntohs(v4.sin_port);
        std::memcpy(out.address.data(), &v4.sin_addr, 4);
        return out;
    }
    if (peer->sa_family == AF_INET6 && length >= static_cast<socklen_t>(sizeof(sockaddr_in6))) {
        sockaddr_in6 v6{};
        std::memcpy(&v6, peer, sizeof v6);
        return FromV6(v6.sin6_addr.s6_addr, ntohs(v6.sin6_port));
    }
    return std::nullopt;
}

std::string Endpoint::AddressText() const {
    char text[INET6_ADDRSTRLEN] = {};
    inet_ntop(family == Family::kV4 ? AF_INET : AF_INET6, address.data(), text, sizeof text);
    return text;
}

std::string Endpoint::RedactedAddress() const {
    if (family == Family::kV4) {
        return std::to_string(address[0]) + "." + std::to_string(address[1]) + "." + std::to_string(address[2]) + ".x";
    }
    std::string out;
    for (std::size_t group = 0; group < 3; ++group) {
        char text[8];
        const unsigned value = (unsigned{address[2 * group]} << 8) | address[2 * group + 1];
        std::snprintf(text, sizeof text, "%x:", value);
        out += text;
    }
    return out + ":x";
}

std::uint64_t Endpoint::Key() const {
    if (family == Family::kV4) {
        std::uint32_t v4 = 0;
        for (std::size_t i = 0; i < 4; ++i) v4 = (v4 << 8) | address[i];
        return (std::uint64_t{v4} << 16) | port;
    }
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    const auto mix = [&hash](std::uint8_t byte) {
        hash ^= byte;
        hash *= 0x100000001b3ULL;
    };
    for (const std::uint8_t byte : address) mix(byte);
    mix(static_cast<std::uint8_t>(port >> 8));
    mix(static_cast<std::uint8_t>(port & 0xff));
    return hash | (1ULL << 63);
}

std::string RedactAddress(std::string_view address) {
    const std::optional<Endpoint> parsed = ParseEndpoint(address, 0);
    return parsed ? parsed->RedactedAddress() : std::string(address);
}

std::optional<GameServerEndpoint> ParseGameServerLog(std::string_view message) {
    const std::size_t marker = message.find(kUdmux);
    if (marker == std::string_view::npos) return std::nullopt;
    std::string_view rest = message.substr(marker + kUdmux.size());
    const std::size_t comma = rest.find(',');
    if (comma == std::string_view::npos || comma > kLongestAddress) return std::nullopt;
    const std::string_view address = rest.substr(0, comma);
    rest.remove_prefix(comma + 1);
    const std::size_t port_at = rest.find(kPort);
    if (port_at == std::string_view::npos) return std::nullopt;
    rest.remove_prefix(port_at + kPort.size());
    unsigned port = 0;
    const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), port);
    if (error != std::errc() || end == rest.data() || port == 0 || port > 65535) return std::nullopt;
    const std::optional<Endpoint> endpoint = ParseEndpoint(address, static_cast<std::uint16_t>(port));
    if (!endpoint) return std::nullopt;
    return GameServerEndpoint{endpoint->AddressText(), endpoint->port, *endpoint};
}

}
