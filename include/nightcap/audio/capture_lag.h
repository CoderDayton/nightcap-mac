// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>

namespace nightcap::audio {

// Whether a mic has fallen behind the clock for good. Its lag is the time
// since the first slice less the audio received since; the least lag seen is
// where it started, so only lag gained since counts. More than kLimitNs of it,
// held for kHoldNs, is audio queued that will not catch up: a stall hands its
// backlog over within moments. Lag gained slower than 1 ms a second is a slow
// device clock (1000 ppm), with nothing queued, so it never counts.
class CaptureLag {
public:
    static constexpr std::int64_t kLimitNs = 150'000'000;
    static constexpr std::int64_t kHoldNs = 1'000'000'000;
    static constexpr std::int64_t kDriftDivisor = 1000;

    void reset() { started_ = false; }

    // `now` is host nanoseconds when `frames` more frames arrived.
    bool behind(std::uint64_t now, std::uint64_t frames, double rate) {
        const auto clock = static_cast<std::int64_t>(now);
        if (!started_) {
            started_ = true;
            over_ = false;
            start_ = clock;
            frames_ = frames;
            least_ = -ns_for(frames, rate);
            least_at_ = clock;
            return false;
        }
        frames_ += frames;
        const std::int64_t lag = clock - start_ - ns_for(frames_, rate);
        if (lag <= least_) {
            least_ = lag;
            least_at_ = clock;
        }
        const std::int64_t gained = lag - least_;
        if (gained <= kLimitNs || gained <= (clock - least_at_) / kDriftDivisor) {
            over_ = false;
            return false;
        }
        if (!over_) {
            over_ = true;
            over_since_ = clock;
        }
        return clock - over_since_ >= kHoldNs;
    }

private:
    static std::int64_t ns_for(std::uint64_t frames, double rate) {
        return rate > 0 ? static_cast<std::int64_t>(static_cast<double>(frames) * 1e9 / rate) : 0;
    }

    bool started_ = false;
    bool over_ = false;
    std::int64_t start_ = 0;
    std::int64_t least_ = 0;
    std::int64_t least_at_ = 0;
    std::int64_t over_since_ = 0;
    std::uint64_t frames_ = 0;
};

}
