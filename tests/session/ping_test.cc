// Copyright 2026 CoderDayton
// Copyright 2026 dim-ghub
// SPDX-License-Identifier: GPL-3.0-or-later AND Apache-2.0

#include "nightcap/session/ping.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <thread>
#include <tuple>
#include <vector>

namespace nightcap::session {
namespace {

constexpr std::int64_t kMs = 1000;
constexpr std::int64_t kSecond = 1'000'000;

TEST(QuicPing, IsTheGameConnectionsSmoothedRtt) {
    QuicRttTracker tracker;
    for (int i = 0; i < 20; ++i) tracker.OnSample(0x1000, 66'400'000, 10 * kSecond + i * 50 * kMs);
    tracker.OnSample(0x2000, 12'000'000, 11 * kSecond);
    EXPECT_EQ(tracker.EstimateMs(11 * kSecond), 66);
}

TEST(QuicPing, ForgetsClosedConnections) {
    QuicRttTracker tracker;
    tracker.OnSample(0x1000, 50'000'000, 10 * kSecond);
    EXPECT_EQ(tracker.EstimateMs(10 * kSecond + 1500 * kMs), 50);
    EXPECT_EQ(tracker.EstimateMs(10 * kSecond + 2500 * kMs), std::nullopt);
    tracker.OnSample(0x2000, 70'000'000, 13 * kSecond);
    EXPECT_EQ(tracker.EstimateMs(13 * kSecond), 70);
    tracker.Reset();
    EXPECT_EQ(tracker.EstimateMs(13 * kSecond), std::nullopt);
}

TEST(QuicPing, IgnoresImplausibleValues) {
    QuicRttTracker tracker;
    tracker.OnSample(0x1000, 0, kSecond);
    tracker.OnSample(0x1000, 60'000'000'000ULL, kSecond);
    EXPECT_EQ(tracker.EstimateMs(kSecond), std::nullopt);
}

TEST(QuicPing, FollowsTheBusiestOfManyConnections) {
    QuicRttTracker tracker;
    std::int64_t now = kSecond;
    for (std::uintptr_t connection = 1; connection <= 8; ++connection) {
        const int samples = connection == 7 ? 30 : 3;
        for (int i = 0; i < samples; ++i)
            tracker.OnSample(connection, (connection == 7 ? 42 : 90) * 1'000'000ULL, now += kMs);
    }
    EXPECT_EQ(tracker.EstimateMs(now), 42);
}

TEST(QuicPing, PrefersTheConnectionToTheGameServer) {
    QuicRttTracker tracker;
    tracker.SetTarget(0xabc);
    for (int i = 0; i < 50; ++i) tracker.OnSample(0x1000, 20'000'000, kSecond + i * kMs, 0x999);
    for (int i = 0; i < 3; ++i) tracker.OnSample(0x2000, 88'000'000, kSecond + i * kMs, 0xabc);
    EXPECT_EQ(tracker.EstimateMs(kSecond + 60 * kMs), 88);
    tracker.SetTarget(0);
    EXPECT_EQ(tracker.EstimateMs(kSecond + 60 * kMs), 20);
}

std::vector<std::tuple<std::int64_t, bool, std::size_t>> Traffic(std::int64_t start, std::int64_t length, int ping_ms,
                                                                 std::size_t ack_bytes) {
    std::vector<std::tuple<std::int64_t, bool, std::size_t>> events;
    unsigned seed = 7;
    for (std::int64_t at = start; at < start + length; at += 16 * kMs) {
        seed = seed * 1103515245U + 12345U;
        const std::int64_t send = at + static_cast<std::int64_t>((seed >> 16) % 7000);
        events.emplace_back(send, true, 300);
        events.emplace_back(send + ping_ms * kMs, false, ack_bytes);
        events.emplace_back(send + 5 * kMs, false, 1134);
    }
    std::sort(events.begin(), events.end());
    return events;
}

void Feed(AckPingEstimator& estimator, const std::vector<std::tuple<std::int64_t, bool, std::size_t>>& events) {
    for (const auto& [at, outgoing, bytes] : events) {
        if (outgoing) {
            estimator.OnSend(at);
        } else {
            estimator.OnReceive(at, bytes);
        }
    }
}

TEST(AckPing, FollowsTheDelayToTheServersAcknowledgments) {
    AckPingEstimator estimator;
    Feed(estimator, Traffic(10 * kSecond, 3 * kSecond, 38, 54));
    const std::optional<int> ping = estimator.EstimateMs(13 * kSecond);
    ASSERT_TRUE(ping);
    EXPECT_NEAR(*ping, 38, 2);
    EXPECT_EQ(estimator.AckBytes(), 54U);
}

TEST(AckPing, LearnsTheAcknowledgmentSize) {
    AckPingEstimator estimator;
    Feed(estimator, Traffic(10 * kSecond, 3 * kSecond, 71, 60));
    EXPECT_EQ(estimator.AckBytes(), 60U);
    EXPECT_NEAR(estimator.EstimateMs(13 * kSecond).value_or(-1), 71, 2);
}

TEST(AckPing, MeasuresPingsOverFourHundredMilliseconds) {
    AckPingEstimator estimator;
    Feed(estimator, Traffic(10 * kSecond, 3 * kSecond, 520, 54));
    EXPECT_NEAR(estimator.EstimateMs(13 * kSecond + 500 * kMs).value_or(-1), 520, 2);
}

TEST(AckPing, IsUnknownWithoutRecentAcknowledgments) {
    AckPingEstimator estimator;
    for (std::int64_t at = kSecond; at < 3 * kSecond; at += 16 * kMs) {
        estimator.OnSend(at);
        estimator.OnReceive(at + 30 * kMs, 1134);
    }
    EXPECT_EQ(estimator.EstimateMs(3 * kSecond), std::nullopt);
    Feed(estimator, Traffic(3 * kSecond, 2 * kSecond, 45, 54));
    EXPECT_TRUE(estimator.EstimateMs(5 * kSecond));
    EXPECT_EQ(estimator.EstimateMs(12 * kSecond), std::nullopt);
}

TEST(AckPing, ResetForgetsThePreviousServer) {
    AckPingEstimator estimator;
    Feed(estimator, Traffic(10 * kSecond, 3 * kSecond, 38, 54));
    ASSERT_TRUE(estimator.EstimateMs(13 * kSecond));
    estimator.Reset();
    EXPECT_EQ(estimator.EstimateMs(13 * kSecond), std::nullopt);
    EXPECT_EQ(estimator.AckBytes(), std::nullopt);
}

TEST(PingRating, RatesPingForTheSignalBars) {
    EXPECT_EQ(RatePing(79), PingRating::kGood);
    EXPECT_EQ(RatePing(80), PingRating::kFair);
    EXPECT_EQ(RatePing(159), PingRating::kFair);
    EXPECT_EQ(RatePing(160), PingRating::kPoor);
}

TEST(PingRating, HoldsTheColourNearAThreshold) {
    EXPECT_EQ(RatePing(82, PingRating::kGood), PingRating::kGood);
    EXPECT_EQ(RatePing(86, PingRating::kGood), PingRating::kFair);
    EXPECT_EQ(RatePing(77, PingRating::kFair), PingRating::kFair);
    EXPECT_EQ(RatePing(74, PingRating::kFair), PingRating::kGood);
    EXPECT_EQ(RatePing(162, PingRating::kFair), PingRating::kFair);
    EXPECT_EQ(RatePing(300, PingRating::kGood), PingRating::kPoor);
}

TEST(PacketRing, HandsEventsOverInOrder) {
    PacketRing ring(5 * kSecond);
    ring.Push(5 * kSecond + 10, true, 300);
    ring.Push(5 * kSecond + 20, false, 54);
    std::vector<PacketEvent> out;
    EXPECT_EQ(ring.Drain(&out), 2U);
    ASSERT_EQ(out.size(), 2U);
    EXPECT_EQ(out[0].time_us, 5 * kSecond + 10);
    EXPECT_TRUE(out[0].outgoing);
    EXPECT_EQ(out[1].bytes, 54U);
    EXPECT_EQ(ring.Drain(&out), 0U);
}

TEST(PacketRing, KeepsTheNewestWhenTheReaderFallsBehind) {
    PacketRing ring;
    for (std::size_t i = 0; i < PacketRing::kSize + 100; ++i) ring.Push(static_cast<std::int64_t>(i), false, 54);
    std::vector<PacketEvent> out;
    EXPECT_EQ(ring.Drain(&out), PacketRing::kSize);
    EXPECT_EQ(out.front().time_us, 100);
    EXPECT_EQ(out.back().time_us, static_cast<std::int64_t>(PacketRing::kSize + 99));
}

TEST(PacketRing, TakesEventsFromSeveralThreads) {
    PacketRing ring;
    std::vector<PacketEvent> out;
    std::atomic<bool> done{false};
    std::thread reader([&] {
        while (!done) ring.Drain(&out);
        ring.Drain(&out);
    });
    std::vector<std::thread> writers;
    for (int w = 0; w < 3; ++w) {
        writers.emplace_back([&ring, w] {
            for (int i = 0; i < 1000; ++i) {
                ring.Push(i, w == 0, static_cast<std::size_t>(w + 1));
                if (i % 64 == 0) std::this_thread::yield();
            }
        });
    }
    for (std::thread& writer : writers) writer.join();
    done = true;
    reader.join();
    EXPECT_EQ(out.size(), 3000U);
    for (const PacketEvent& event : out) EXPECT_TRUE(event.bytes >= 1 && event.bytes <= 3);
}

}
}
