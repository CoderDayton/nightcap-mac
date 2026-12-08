// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/game_server.h"

#include <arpa/inet.h>
#include <gtest/gtest.h>
#include <netinet/in.h>

namespace nightcap::session {
namespace {

TEST(GameServer, ReadsTheGameServerFromRobloxsJoinLine) {
    const auto server = ParseGameServerLog(
        "2026-04-01T10:00:00.000Z,12.3,abcd,6 [FLog::Network] UDMUX Address = 128.116.2.33, Port = 53358 | RCC Server "
        "Address = 10.37.6.90, Port = 53358");
    ASSERT_TRUE(server);
    EXPECT_EQ(server->address, "128.116.2.33");
    EXPECT_EQ(server->port, 53358);
    EXPECT_EQ(server->endpoint.family, Endpoint::Family::kV4);
}

TEST(GameServer, IgnoresOtherLinesAndMalformedAddresses) {
    EXPECT_FALSE(ParseGameServerLog("[FLog::Network] Connected"));
    EXPECT_FALSE(ParseGameServerLog("UDMUX Address = 999.1.1.1, Port = 5"));
    EXPECT_FALSE(ParseGameServerLog("UDMUX Address = 1.2.3.4, Port = 0"));
    EXPECT_FALSE(ParseGameServerLog("UDMUX Address = 1.2.3.4, Port = 70000"));
    EXPECT_FALSE(ParseGameServerLog("UDMUX Address = 1.2.3.4, Something"));
    EXPECT_FALSE(ParseGameServerLog("UDMUX Address = 1.2.3.4"));
    EXPECT_FALSE(ParseGameServerLog("UDMUX Address = " + std::string(80, '1') + ", Port = 5"));
}

TEST(GameServer, ReadsAnIpv6GameServer) {
    const auto plain = ParseGameServerLog("UDMUX Address = 2001:db8:85a3::8a2e:370:7334, Port = 49152 | RCC");
    ASSERT_TRUE(plain);
    EXPECT_EQ(plain->address, "2001:db8:85a3::8a2e:370:7334");
    EXPECT_EQ(plain->endpoint.family, Endpoint::Family::kV6);
    const auto bracketed = ParseGameServerLog("UDMUX Address = [2001:db8::1], Port = 49152");
    ASSERT_TRUE(bracketed);
    EXPECT_EQ(bracketed->address, "2001:db8::1");
}

TEST(GameServer, TreatsAMappedIpv4AddressAsIpv4) {
    const auto mapped = ParseEndpoint("::ffff:128.116.2.33", 5);
    ASSERT_TRUE(mapped);
    EXPECT_EQ(mapped->family, Endpoint::Family::kV4);
    EXPECT_EQ(*mapped, *ParseEndpoint("128.116.2.33", 5));
}

TEST(GameServer, MatchesASocketAddressOfEitherFamily) {
    sockaddr_in v4{};
    v4.sin_family = AF_INET;
    v4.sin_port = htons(53358);
    inet_pton(AF_INET, "128.116.2.33", &v4.sin_addr);
    const auto from_v4 = EndpointFromSockaddr(reinterpret_cast<const sockaddr*>(&v4), sizeof v4);
    ASSERT_TRUE(from_v4);
    EXPECT_EQ(from_v4->Key(), ParseEndpoint("128.116.2.33", 53358)->Key());

    sockaddr_in6 v6{};
    v6.sin6_family = AF_INET6;
    v6.sin6_port = htons(443);
    inet_pton(AF_INET6, "2001:db8::1", &v6.sin6_addr);
    const auto from_v6 = EndpointFromSockaddr(reinterpret_cast<const sockaddr*>(&v6), sizeof v6);
    ASSERT_TRUE(from_v6);
    EXPECT_EQ(from_v6->Key(), ParseEndpoint("2001:db8::1", 443)->Key());
    EXPECT_NE(from_v6->Key(), ParseEndpoint("2001:db8::1", 444)->Key());

    inet_pton(AF_INET6, "::ffff:128.116.2.33", &v6.sin6_addr);
    v6.sin6_port = htons(53358);
    const auto mapped = EndpointFromSockaddr(reinterpret_cast<const sockaddr*>(&v6), sizeof v6);
    ASSERT_TRUE(mapped);
    EXPECT_EQ(mapped->Key(), from_v4->Key());

    EXPECT_FALSE(EndpointFromSockaddr(reinterpret_cast<const sockaddr*>(&v4), sizeof v4 - 1));
    EXPECT_FALSE(EndpointFromSockaddr(nullptr, 0));
}

TEST(GameServer, ShortensAddressesForLogs) {
    EXPECT_EQ(RedactAddress("203.0.113.77"), "203.0.113.x");
    EXPECT_EQ(RedactAddress("2001:db8:85a3::8a2e:370:7334"), "2001:db8:85a3::x");
    EXPECT_EQ(RedactAddress("not an address"), "not an address");
}

}
}
