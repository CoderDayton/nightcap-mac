// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>

#include "nightcap/base/result.h"
#include "nightcap/graphics/texture_override.h"

namespace nightcap::graphics::texture {

inline constexpr std::uint32_t kMaxPngSide = 8192;
inline constexpr std::size_t kMaxPngBytes = std::size_t{64} << 20;

Result<RgbaImage> ReadPng(const std::filesystem::path& path);
Result<void> WritePng(const std::filesystem::path& path, const RgbaImage& image);

}
