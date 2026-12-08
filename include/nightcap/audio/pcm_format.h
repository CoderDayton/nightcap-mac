// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>

#include "nightcap/base/result.h"

namespace nightcap::audio {

enum class SampleFormat : std::uint8_t { kU8, kS16, kS32, kF32 };

struct PcmFormat {
    SampleFormat sample = SampleFormat::kF32;
    int rate = 48000;
    int channels = 2;
};

inline constexpr int kMinRate = 8000;
inline constexpr int kMaxRate = 384000;
inline constexpr int kMaxChannels = 8;
inline constexpr std::uint32_t kMaxFrameMs = 1000;

std::size_t bytes_per_sample(SampleFormat sample);
std::size_t bytes_per_frame(const PcmFormat& format);
Result<void> validate_format(const PcmFormat& format);
Result<std::size_t> recording_buffer_bytes(const PcmFormat& format, std::uint32_t frame_ms);

}
