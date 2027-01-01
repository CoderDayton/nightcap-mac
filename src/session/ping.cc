// Copyright 2026 CoderDayton
// Copyright 2026 dim-ghub
// SPDX-License-Identifier: GPL-3.0-or-later AND Apache-2.0

#include "nightcap/session/ping.h"

namespace nightcap::session {
namespace {

constexpr int kFairFrom = 80;
constexpr int kPoorFrom = 160;
constexpr int kHysteresisMs = 5;

int Rank(PingRating rating) { return static_cast<int>(rating); }

}

PingRating RatePing(int ms) {
    if (ms < kFairFrom) return PingRating::kGood;
    if (ms < kPoorFrom) return PingRating::kFair;
    return PingRating::kPoor;
}

PingRating RatePing(int ms, PingRating previous) {
    const PingRating raw = RatePing(ms);
    if (Rank(raw) > Rank(previous))
        return RatePing(ms - kHysteresisMs) == previous ? previous : RatePing(ms - kHysteresisMs);
    if (Rank(raw) < Rank(previous))
        return RatePing(ms + kHysteresisMs) == previous ? previous : RatePing(ms + kHysteresisMs);
    return raw;
}

}
