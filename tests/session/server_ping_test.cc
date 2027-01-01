// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/server_ping.h"

#include <arpa/inet.h>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <ctime>
#include <thread>

#include "support/fake_stun.h"

namespace nightcap::session {
namespace {

constexpr std::int64_t kMs = 1000;
constexpr std::int64_t kSecond = 1'000'000;

std::int64_t MonotonicUs() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return std::int64_t{now.tv_sec} * kSecond + now.tv_nsec / 1000;
}

using test_support::FakeStun;

std::optional<int> RunFor(StunPinger& pinger, std::int64_t length) {
    const std::int64_t deadline = MonotonicUs() + length;
    std::optional<int> ms;
    while (!ms && MonotonicUs() < deadline) {
        pinger.Tick(MonotonicUs());
        ms = pinger.EstimateMs(MonotonicUs());
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return ms;
}

TEST(StunPingTest, NothingWithoutAServer) {
    StunPinger pinger;
    pinger.Tick(MonotonicUs());
    EXPECT_EQ(pinger.EstimateMs(MonotonicUs()), std::nullopt);
}

TEST(StunPingTest, FindsTheStunServerBesideTheGameServerAndTimesIt) {
    FakeStun stun("127.0.0.70");
    ASSERT_TRUE(stun.bound()) << "port 3478 is taken on 127.0.0.70";
    StunPinger pinger;
    ASSERT_TRUE(pinger.Target(*ParseEndpoint("127.0.0.33", 51031)));
    const std::optional<int> ms = RunFor(pinger, 3 * kSecond);
    ASSERT_TRUE(ms) << "no binding response";
    EXPECT_LT(*ms, 50);
    ASSERT_TRUE(pinger.Responder());
    EXPECT_EQ(pinger.Responder()->AddressText(), "127.0.0.70");
}

TEST(StunPingTest, ABlockWithoutAStunServerGivesNothing) {
    StunPinger pinger;
    ASSERT_TRUE(pinger.Target(*ParseEndpoint("127.0.1.33", 51031)));
    EXPECT_EQ(RunFor(pinger, 500 * kMs), std::nullopt);
}

TEST(StunPingTest, ASiblingBlockIsSearchedWhenTheServersOwnHasNoStunServer) {
    FakeStun stun("127.0.5.72");
    ASSERT_TRUE(stun.bound()) << "port 3478 is taken on 127.0.5.72";
    StunPinger pinger;
    ASSERT_TRUE(pinger.Target(*ParseEndpoint("127.0.6.33", 51031)));
    pinger.Tick(MonotonicUs());
    pinger.Sibling(*ParseEndpoint("127.0.5.0", 0));
    const std::optional<int> ms = RunFor(pinger, 3 * kSecond);
    ASSERT_TRUE(ms) << "the sibling block was not searched";
    ASSERT_TRUE(pinger.Responder());
    EXPECT_EQ(pinger.Responder()->AddressText(), "127.0.5.72");
}

TEST(StunPingTest, AReplyToNoRequestOfOursIsIgnored) {
    FakeStun stun("127.0.2.70", false);
    ASSERT_TRUE(stun.bound()) << "port 3478 is taken on 127.0.2.70";
    StunPinger pinger;
    ASSERT_TRUE(pinger.Target(*ParseEndpoint("127.0.2.33", 51031)));
    EXPECT_EQ(RunFor(pinger, 500 * kMs), std::nullopt);
}

TEST(StunPingTest, AnOldReplyGoesStale) {
    FakeStun stun("127.0.3.70");
    ASSERT_TRUE(stun.bound()) << "port 3478 is taken on 127.0.3.70";
    StunPinger pinger;
    ASSERT_TRUE(pinger.Target(*ParseEndpoint("127.0.3.33", 51031)));
    ASSERT_TRUE(RunFor(pinger, 3 * kSecond));
    EXPECT_EQ(pinger.EstimateMs(MonotonicUs() + StunPinger::kStaleUs + kSecond), std::nullopt);
}

TEST(StunPingTest, ComesBackAfterALongSilence) {
    FakeStun stun("127.0.8.70");
    ASSERT_TRUE(stun.bound()) << "port 3478 is taken on 127.0.8.70";
    StunPinger pinger;
    ASSERT_TRUE(pinger.Target(*ParseEndpoint("127.0.8.33", 51031)));
    ASSERT_TRUE(RunFor(pinger, 3 * kSecond));
    const std::int64_t later = MonotonicUs() + 600 * kSecond;
    EXPECT_EQ(pinger.EstimateMs(later), std::nullopt);
    std::optional<int> ms;
    for (int i = 0; i < 300 && !ms; ++i) {
        pinger.Tick(later);
        ms = pinger.EstimateMs(later);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_TRUE(ms);
}

TEST(StunPingTest, AnIpv6ServerIsNotPinged) {
    StunPinger pinger;
    EXPECT_FALSE(pinger.Target(*ParseEndpoint("2001:db8::1", 51031)));
}

}
}
