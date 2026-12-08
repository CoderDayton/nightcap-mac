// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <cstdint>

namespace nightcap::audio {

// Host times for captured slices, spaced by their sample count. SDL can hand
// several slices over at once; stamping each from the clock would bunch them
// together. A slice is handed over only after it was captured, so the clock
// can run late but never early: the count follows its lower edge. A clock
// earlier than the count moves the count down to it at once; a later one
// eases it up by at most 1% of a slice per slice, enough to follow a device
// up to 1% slow. Only a gap past kResyncNs (a stall or a restart) re-anchors.
class CaptureClock {
public:
    static constexpr std::int64_t kResyncNs = 200'000'000;

    void reset() { anchored_ = false; }

    // Takes and returns host nanoseconds; the result is the slice's first frame.
    std::uint64_t stamp(std::uint64_t now, std::uint64_t frames, double rate) {
        const auto length = static_cast<std::int64_t>(ns_for(frames, rate));
        const std::int64_t clock = std::max<std::int64_t>(static_cast<std::int64_t>(now) - length, 0);
        if (anchored_) {
            const std::int64_t counted = anchor_ + static_cast<std::int64_t>(ns_for(counted_frames_, rate));
            const std::int64_t error = clock - counted;
            if (error <= kResyncNs && error >= -kResyncNs) {
                counted_frames_ += frames;
                if (error < 0) {
                    anchor_ += error;
                    return static_cast<std::uint64_t>(clock);
                }
                anchor_ += std::min(error / kSteerDivisor, length / 100);
                return static_cast<std::uint64_t>(counted);
            }
        }
        anchored_ = true;
        anchor_ = clock;
        counted_frames_ = frames;
        return static_cast<std::uint64_t>(clock);
    }

private:
    // Late wake-ups make the clock error jump by a slice or two; a slow steer
    // averages that out instead of passing it on.
    static constexpr std::int64_t kSteerDivisor = 32;

    static std::uint64_t ns_for(std::uint64_t frames, double rate) {
        return rate > 0 ? static_cast<std::uint64_t>(static_cast<double>(frames) * 1e9 / rate) : 0;
    }

    bool anchored_ = false;
    std::int64_t anchor_ = 0;
    std::uint64_t counted_frames_ = 0;
};

}
