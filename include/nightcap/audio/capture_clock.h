// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>

namespace nightcap::audio {

// Host times for captured slices, spaced by their sample count. SDL can hand
// several slices over at once; stamping each from the clock would bunch them
// together. The count re-anchors to the clock when they drift apart.
class CaptureClock {
 public:
  static constexpr std::uint64_t kSlackNs = 50'000'000;

  void reset() { anchored_ = false; }

  // Takes and returns host nanoseconds; the result is the slice's first frame.
  std::uint64_t stamp(std::uint64_t now, std::uint64_t frames, double rate) {
    const std::uint64_t length = ns_for(frames, rate);
    const std::uint64_t clock = now > length ? now - length : 0;
    if (anchored_) {
      const std::uint64_t counted = anchor_ + ns_for(counted_frames_, rate);
      const std::uint64_t gap = counted > clock ? counted - clock : clock - counted;
      if (gap <= kSlackNs) {
        counted_frames_ += frames;
        return counted;
      }
    }
    anchored_ = true;
    anchor_ = clock;
    counted_frames_ = frames;
    return clock;
  }

 private:
  static std::uint64_t ns_for(std::uint64_t frames, double rate) {
    return rate > 0 ? static_cast<std::uint64_t>(static_cast<double>(frames) * 1e9 / rate) : 0;
  }

  bool anchored_ = false;
  std::uint64_t anchor_ = 0;
  std::uint64_t counted_frames_ = 0;
};

}
