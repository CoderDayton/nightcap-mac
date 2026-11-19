// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

#include "nightcap/graphics/texture_override.h"

namespace nightcap::graphics::texture {

bool IsBlockCompressed(TexelLayout layout);
std::size_t BlockBytes(TexelLayout layout);
std::size_t RowBytes(TexelLayout layout, std::uint32_t width);
std::uint32_t Rows(TexelLayout layout, std::uint32_t height);

bool DecodeBlocks(TexelLayout layout, std::uint32_t width, std::uint32_t height, const std::uint8_t* blocks,
                  std::size_t pitch, std::uint8_t* rgba);

std::optional<RgbaImage> ToRgba(TexelLayout layout, std::uint32_t width, std::uint32_t height,
                                const std::uint8_t* bytes, std::size_t pitch);

}
