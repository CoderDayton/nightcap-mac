// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <vector>

#include "nightcap/graphics/texture_override.h"

namespace nightcap::graphics::texture {

bool ResampleRgba(const RgbaImage& source, std::uint32_t width, std::uint32_t height, RgbaImage& out);

std::uint32_t FullMipCount(std::uint32_t width, std::uint32_t height);

std::vector<RgbaImage> BuildMipChain(RgbaImage level0, std::uint32_t levels);

}
