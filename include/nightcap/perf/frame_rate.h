// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::perf {

struct FrameRate {
  enum class Mode { kClientDefault, kDisplay, kFixed, kUnlimited };
  Mode mode = Mode::kClientDefault;
  int fps = 0;
};

inline constexpr int kSchedulerFpsCeiling = 240;
inline constexpr int kUnlimitedCap = 9999;

std::optional<int> saved_settings_cap(const FrameRate& rate);
Result<std::string> merge_frame_rate_flags(const FrameRate& rate, std::string_view base_json);
Result<void> write_saved_settings_cap(const std::filesystem::path& settings_directory, int fps);

}
