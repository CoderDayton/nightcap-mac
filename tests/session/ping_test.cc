// Copyright 2026 CoderDayton
// Copyright 2026 dim-ghub
// SPDX-License-Identifier: GPL-3.0-or-later AND Apache-2.0

#include "nightcap/session/ping.h"

#include <gtest/gtest.h>

#include <atomic>
#include <thread>
#include <vector>

namespace nightcap::session {
namespace {

constexpr std::int64_t kSecond = 1'000'000;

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
