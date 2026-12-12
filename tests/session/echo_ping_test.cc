// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/echo_ping.h"

#include <gtest/gtest.h>

#include <chrono>
#include <ctime>
#include <thread>

namespace nightcap::session {
namespace {

constexpr std::int64_t kMs = 1000;
constexpr std::int64_t kSecond = 1'000'000;

std::int64_t MonotonicUs() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return std::int64_t{now.tv_sec} * kSecond + now.tv_nsec / 1000;
}

TEST(SteadyPingTest, ASingleJumpDoesNotShow) {
    SteadyPing steady;
    std::int64_t now = 0;
    for (int i = 0; i < 6; ++i, now += 250 * kMs) steady.Feed(now, 50);
    EXPECT_EQ(steady.Feed(now, 400), 50);
    now += 250 * kMs;
    EXPECT_EQ(steady.Feed(now, 52), 50);
}

TEST(SteadyPingTest, ALastingChangeShows) {
    SteadyPing steady;
    std::int64_t now = 0;
    for (int i = 0; i < 8; ++i, now += 250 * kMs) steady.Feed(now, 50);
    std::optional<int> shown;
    for (int i = 0; i < 8; ++i, now += 250 * kMs) shown = steady.Feed(now, 120);
    EXPECT_EQ(shown, 120);
}

TEST(SteadyPingTest, AGapKeepsTheLastValueThenClears) {
    SteadyPing steady;
    std::int64_t now = 0;
    for (int i = 0; i < 4; ++i, now += 250 * kMs) steady.Feed(now, 60);
    EXPECT_EQ(steady.Feed(now + 2 * kSecond, std::nullopt), 60);
    EXPECT_EQ(steady.Feed(now + SteadyPing::kHoldUs + kSecond, std::nullopt), std::nullopt);
}

TEST(SteadyPingTest, ResetForgetsTheOldServer) {
    SteadyPing steady;
    steady.Feed(0, 60);
    steady.Reset();
    EXPECT_EQ(steady.Feed(kMs, std::nullopt), std::nullopt);
}

TEST(EchoPingTest, NothingWithoutAServer) {
    EchoPinger echo;
    echo.Tick(MonotonicUs());
    EXPECT_EQ(echo.EstimateMs(MonotonicUs()), std::nullopt);
}

TEST(EchoPingTest, MeasuresTheRoundTripToAServer) {
    EchoPinger echo;
    const std::optional<Endpoint> loopback = ParseEndpoint("127.0.0.1", 0);
    ASSERT_TRUE(loopback);
    if (!echo.Target(*loopback)) GTEST_SKIP() << "this system does not let users ping (net.ipv4.ping_group_range)";
    const std::int64_t deadline = MonotonicUs() + 3 * kSecond;
    std::optional<int> ms;
    while (!ms && MonotonicUs() < deadline) {
        echo.Tick(MonotonicUs());
        ms = echo.EstimateMs(MonotonicUs());
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    ASSERT_TRUE(ms) << "no echo reply from loopback";
    EXPECT_GE(*ms, 0);
    EXPECT_LT(*ms, 50);
}

TEST(EchoPingTest, AnOldReplyGoesStale) {
    EchoPinger echo;
    const std::optional<Endpoint> loopback = ParseEndpoint("127.0.0.1", 0);
    ASSERT_TRUE(loopback);
    if (!echo.Target(*loopback)) GTEST_SKIP() << "this system does not let users ping (net.ipv4.ping_group_range)";
    const std::int64_t deadline = MonotonicUs() + 3 * kSecond;
    std::int64_t now = MonotonicUs();
    while (!echo.EstimateMs(now) && now < deadline) {
        echo.Tick(now);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        now = MonotonicUs();
    }
    ASSERT_TRUE(echo.EstimateMs(now));
    EXPECT_EQ(echo.EstimateMs(now + EchoPinger::kStaleUs + kSecond), std::nullopt);
}

}
}
