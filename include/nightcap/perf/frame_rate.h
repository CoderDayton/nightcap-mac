// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>

#include "nightcap/base/result.h"

namespace nightcap::perf {

struct FrameRate {
    enum class Mode { kClientDefault, kDisplay, kFixed, kUnlimited, kVrr };
    Mode mode = Mode::kClientDefault;
    int fps = 0;
};

inline constexpr int kUnlimitedCap = 9999;
// How far under the refresh rate kVrr caps, so frames don't queue at the screen's limit.
inline constexpr int kVrrHeadroom = 3;

// display_hz is the screen's refresh rate, used by kDisplay and kVrr; 0 when unknown.
std::optional<int> saved_settings_cap(const FrameRate& rate, double display_hz = 0);
Result<void> write_saved_settings_cap(const std::filesystem::path& settings_directory, int fps);

}
