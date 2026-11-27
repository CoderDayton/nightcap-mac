// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <cstdint>

namespace nightcap::audio {

// Host times for captured slices, spaced by their sample count. SDL can hand
// several slices over at once; stamping each from the clock would bunch them
// together. The device clock drifts from the host clock, so the count is
// steered toward the clock by at most 1% of a slice per slice: spacing stays
// even and a drift of up to 1% is followed without a jump. Only a gap past
// kResyncNs (a stall or a restart) re-anchors at once.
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
        anchor_ += std::clamp(error / kSteerDivisor, -length / 100, length / 100);
        return static_cast<std::uint64_t>(std::max<std::int64_t>(counted, 0));
      }
    }
    anchored_ = true;
    anchor_ = clock;
    counted_frames_ = frames;
    return static_cast<std::uint64_t>(clock);
  }

 private:
  // Bursts make the clock error jump by a slice or two; a slow steer averages
  // that out instead of passing it on.
  static constexpr std::int64_t kSteerDivisor = 32;

  static std::uint64_t ns_for(std::uint64_t frames, double rate) {
    return rate > 0 ? static_cast<std::uint64_t>(static_cast<double>(frames) * 1e9 / rate) : 0;
  }

  bool anchored_ = false;
  std::int64_t anchor_ = 0;
  std::uint64_t counted_frames_ = 0;
};

}
