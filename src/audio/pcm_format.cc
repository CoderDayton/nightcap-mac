// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/audio/pcm_format.h"

#include <climits>
#include <string>

namespace nightcap::audio {

std::size_t bytes_per_sample(SampleFormat sample) {
    switch (sample) {
    case SampleFormat::kU8: return 1;
    case SampleFormat::kS16: return 2;
    case SampleFormat::kS32:
    case SampleFormat::kF32: return 4;
    }
    return 0;
}

std::size_t bytes_per_frame(const PcmFormat& format) {
    return format.channels > 0 ? bytes_per_sample(format.sample) * static_cast<std::size_t>(format.channels) : 0;
}

Result<void> validate_format(const PcmFormat& format) {
    if (bytes_per_sample(format.sample) == 0) {
        return fail("invalid audio sample format " + std::to_string(static_cast<int>(format.sample)));
    }
    if (format.rate < kMinRate || format.rate > kMaxRate) {
        return fail("invalid audio sample rate " + std::to_string(format.rate) + " Hz (allowed " +
                    std::to_string(kMinRate) + "-" + std::to_string(kMaxRate) + ")");
    }
    if (format.channels < 1 || format.channels > kMaxChannels) {
        return fail("invalid audio channel count " + std::to_string(format.channels) + " (allowed 1-" +
                    std::to_string(kMaxChannels) + ")");
    }
    return {};
}

Result<std::size_t> recording_buffer_bytes(const PcmFormat& format, std::uint32_t frame_ms) {
    NIGHTCAP_TRY_VOID(validate_format(format));
    if (frame_ms < 1 || frame_ms > kMaxFrameMs) {
        return fail("invalid audio frame duration " + std::to_string(frame_ms) + " ms (allowed 1-" +
                    std::to_string(kMaxFrameMs) + ")");
    }
    const std::uint64_t scaled = static_cast<std::uint64_t>(format.rate) * frame_ms;
    if (scaled % 1000 != 0) {
        return fail("invalid audio frame duration " + std::to_string(frame_ms) + " ms at " +
                    std::to_string(format.rate) + " Hz: not a whole number of frames");
    }
    const std::uint64_t bytes = scaled / 1000 * bytes_per_frame(format);
    if (bytes > static_cast<std::uint64_t>(INT_MAX)) {
        return fail("invalid audio frame duration: " + std::to_string(bytes) + " bytes does not fit an int");
    }
    return static_cast<std::size_t>(bytes);
}

}
