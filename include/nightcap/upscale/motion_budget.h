// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_MOTION_BUDGET_H_
#define NIGHTCAP_UPSCALE_MOTION_BUDGET_H_

#include <algorithm>
#include <cstdint>

namespace nightcap::upscale {

// How much of a crowd's motion fits in a set share of the frame, from what the
// last frames took.
class MotionBudget {
public:
    struct Limits {
        double share;
        std::uint32_t start;
        std::uint32_t least;
        std::uint32_t most;
    };
    static constexpr Limits kGpuTriangles{0.04, 400'000, 60'000, 16'000'000};
    static constexpr Limits kCpuPoses{0.03, 200, 64, 200};
    // Longer frames count as this, so a hitch earns nothing.
    static constexpr double kLongestFrameNs = 1e9 / 30.0;

    explicit MotionBudget(const Limits& limits) : limits_(limits), count_(limits.start) {}

    std::uint32_t count() const { return static_cast<std::uint32_t>(count_); }

    void Learn(double spent_ns, double frame_ns, std::uint32_t done, bool short_of) {
        if (!(spent_ns > 0.0) || !(frame_ns > 0.0) || done == 0) return;
        const double may_spend = limits_.share * std::min(frame_ns, kLongestFrameNs);
        const double fits = done * may_spend / spent_ns;
        // Within its share, only a crowd that didn't fit is a reason to change.
        if (spent_ns <= may_spend ? !short_of || fits <= count_ : fits >= count_) return;
        count_ = std::clamp<double>(count_ + (fits - count_) / 8.0, limits_.least, limits_.most);
    }

private:
    Limits limits_;
    double count_;
};

}  // namespace nightcap::upscale

#endif
