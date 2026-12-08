// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::audio {

enum class Direction : std::uint8_t { kPlayback, kRecording };

struct DeviceEntry {
    std::uint32_t id = 0;
    std::string name;
};

struct DeviceChoice {
    bool is_default = true;
    std::uint32_t id = 0;
    std::string name;
};

inline constexpr std::size_t kMaxSettingBytes = 512;

Result<void> validate_setting(std::string_view setting);
Result<DeviceChoice> match_setting(Direction direction, std::string_view setting, std::span<const DeviceEntry> devices);

}
