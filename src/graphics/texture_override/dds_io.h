// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>

#include "nightcap/base/result.h"
#include "nightcap/graphics/texture_override.h"

namespace nightcap::graphics::texture {

inline constexpr std::uint32_t kMaxDdsSide = 8192;

Result<RgbaImage> ReadDds(const std::filesystem::path& path);

}
