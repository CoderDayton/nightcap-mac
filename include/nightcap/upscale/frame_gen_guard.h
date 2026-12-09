// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <cstdint>

namespace nightcap::upscale {

// It pauses when generating would leave fewer frames on screen than not, or
// real frames fall under sixty a second, where the added delay and the gaps
// generated frames must fill grow too large. Costing real frames alone is
// fine: 240 real and 480 shown beats 300. Where the motion can be worked out
// at half size, it does that first, and stays there.
class FrameGenGuard {
public:
    struct Sample {
        // busy_ms includes generation_ms.
        double interval_ms = 0.0;
        double busy_ms = 0.0;
        double generation_ms = 0.0;
        bool may_halve = false;
    };
    enum class Change { kNone, kPaused, kResumed, kHalved };

    Change Step(const Sample& sample) {
        if (sample.busy_ms <= 0.0 || sample.interval_ms <= 0.0) return Change::kNone;
        const bool turning = paused_ ? WouldGain(sample) : Loses(sample);
        streak_ = turning ? streak_ + 1 : 0;
        if (streak_ < (paused_ ? kResumeFrames : kPauseFrames)) return Change::kNone;
        streak_ = 0;
        if (!paused_ && sample.may_halve && !halved_) {
            halved_ = true;
            return Change::kHalved;
        }
        paused_ = !paused_;
        return paused_ ? Change::kPaused : Change::kResumed;
    }

    bool paused() const { return paused_; }
    bool halved() const { return halved_; }

private:
    static constexpr std::uint32_t kPauseFrames = 60;
    static constexpr std::uint32_t kResumeFrames = 120;
    static constexpr double kFloorMs = 1000.0 / 60.0;
    // Resuming needs about 66 real frames and 1.8x the frames shown, so it
    // does not turn back and forth at either bar.
    static constexpr double kResumeFloorMs = 15.0;
    static constexpr double kResumeGain = 1.8;
    static constexpr double kBoundShare = 0.92;

    bool Loses(const Sample& sample) {
        generation_ms_ = sample.generation_ms;
        if (sample.interval_ms > kFloorMs) return true;
        // Without generating, a GPU-bound frame would take the game's own GPU
        // time, or what the CPU took the last time it was paused.
        const bool gpu_bound = sample.busy_ms > kBoundShare * sample.interval_ms;
        const double alone_ms = std::max(sample.busy_ms - sample.generation_ms, ungenerated_ms_);
        return gpu_bound && sample.interval_ms > 2.0 * alone_ms;
    }

    // Nothing generates while paused; its cost is the last one measured.
    bool WouldGain(const Sample& sample) {
        ungenerated_ms_ =
            ungenerated_ms_ == 0.0 ? sample.interval_ms : ungenerated_ms_ * 0.9 + sample.interval_ms * 0.1;
        const double with_ms = std::max(sample.interval_ms, sample.busy_ms + generation_ms_);
        return with_ms < kResumeFloorMs && with_ms < kResumeGain * sample.interval_ms;
    }

    bool paused_ = false;
    bool halved_ = false;
    double generation_ms_ = 0.0;
    double ungenerated_ms_ = 0.0;
    std::uint32_t streak_ = 0;
};

}
