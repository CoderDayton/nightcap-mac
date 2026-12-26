// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>

namespace nightcap::metal {

inline constexpr std::uint64_t kPresentSlackNs = 1'000'000;

// Picks when each frame with a minimum duration is shown.
//
// It steps from the last frame's slot, so present time and wake-up delay don't stack into a lower rate, but never
// comes more than kPresentSlackNs sooner than asked after the last shown frame. A late frame moves every later slot
// back while the game's own clock stays put, so frames would then wait in line for good. That lost time is paid back
// with slightly shorter steps while frames wait, which never lifts the average above the asked rate.
class PresentPacer {
public:
    std::uint64_t Due(std::uint64_t asked_at_ns, std::uint64_t interval_ns, std::uint64_t ready_ns,
                      std::uint64_t last_shown_ns) {
        if (slot_ns_ == 0) {
            // The first slot is no earlier than its frame, or the next one would look late.
            slot_ns_ = std::max({asked_at_ns, last_shown_ns + interval_ns, ready_ns});
            return slot_ns_;
        }
        const std::uint64_t floor_ns = last_shown_ns + interval_ns - std::min(interval_ns, kPresentSlackNs);
        const std::uint64_t step_ns = slot_ns_ + interval_ns;
        std::uint64_t next_ns = step_ns;
        if (floor_ns > step_ns) {
            lost_ns_ = std::min(lost_ns_ + (floor_ns - step_ns), kMostLostIntervals * interval_ns);
        } else if (const std::uint64_t wanted_ns = ready_ns + interval_ns / kCushionPart; step_ns > wanted_ns) {
            next_ns -= std::min({lost_ns_, step_ns - wanted_ns, interval_ns / kCatchUpPart});
        }
        slot_ns_ = std::max({asked_at_ns, floor_ns, next_ns});
        // The floor can allow less than next_ns asked for; only the time really gained is paid back.
        if (slot_ns_ < step_ns) lost_ns_ -= step_ns - slot_ns_;
        return slot_ns_;
    }

    void Reset() { slot_ns_ = lost_ns_ = 0; }

private:
    // Waiting this part of an interval evens out frames that finish early or late.
    static constexpr std::uint64_t kCushionPart = 4;
    // 0.8% faster stays inside the 3 fps the VRR cap leaves below the refresh rate, up to 380 Hz.
    static constexpr std::uint64_t kCatchUpPart = 128;
    static constexpr std::uint64_t kMostLostIntervals = 8;

    std::uint64_t slot_ns_ = 0;
    std::uint64_t lost_ns_ = 0;
};

}  // namespace nightcap::metal
