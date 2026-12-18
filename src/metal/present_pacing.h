// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>

namespace nightcap::metal {

inline constexpr std::uint64_t kPresentSlackNs = 1'000'000;

// Steps from the last frame's slot so present time and wake-up delay don't stack into a lower rate, but never
// comes more than kPresentSlackNs sooner than asked after the last shown frame.
inline std::uint64_t MinimumDurationDue(std::uint64_t asked_at_ns, std::uint64_t interval_ns,
                                        std::uint64_t last_slot_ns, std::uint64_t last_shown_ns) {
    const std::uint64_t slack_ns = last_slot_ns != 0 ? kPresentSlackNs : 0;
    const std::uint64_t floor_ns = std::max(last_shown_ns + interval_ns, slack_ns) - slack_ns;
    return std::max({asked_at_ns, floor_ns, last_slot_ns + interval_ns});
}

}  // namespace nightcap::metal
