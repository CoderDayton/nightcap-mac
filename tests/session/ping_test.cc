// Copyright 2026 CoderDayton
// Copyright 2026 dim-ghub
// SPDX-License-Identifier: GPL-3.0-or-later AND Apache-2.0

#include "nightcap/session/ping.h"

#include <gtest/gtest.h>

namespace nightcap::session {
namespace {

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

}
}
