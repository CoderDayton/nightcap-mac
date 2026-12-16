// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bc_decode.h"

#include <array>
#include <cstring>
#include <utility>

namespace nightcap::graphics::texture {
namespace {

using Texel = std::array<std::uint8_t, 4>;
using Block = std::array<Texel, 16>;

std::uint32_t Read16(const std::uint8_t* p) { return static_cast<std::uint32_t>(p[0] | (p[1] << 8)); }

std::uint64_t ReadLe(const std::uint8_t* p, std::size_t bytes) {
    std::uint64_t value = 0;
    for (std::size_t i = bytes; i-- > 0;) value = (value << 8) | p[i];
    return value;
}

Texel Expand565(std::uint32_t c) {
    const std::uint32_t r = (c >> 11) & 31;
    const std::uint32_t g = (c >> 5) & 63;
    const std::uint32_t b = c & 31;
    return {
        static_cast<std::uint8_t>((r << 3) | (r >> 2)), static_cast<std::uint8_t>((g << 2) | (g >> 4)),
        static_cast<std::uint8_t>((b << 3) | (b >> 2)), 255};
}

void DecodeColour(const std::uint8_t* p, bool always_four, Block& out) {
    const std::uint32_t raw0 = Read16(p);
    const std::uint32_t raw1 = Read16(p + 2);
    std::array<Texel, 4> palette{Expand565(raw0), Expand565(raw1), {}, {}};
    const Texel& c0 = palette[0];
    const Texel& c1 = palette[1];
    if (always_four || raw0 > raw1) {
        for (std::size_t ch = 0; ch < 3; ++ch) {
            palette[2][ch] = static_cast<std::uint8_t>((2 * c0[ch] + c1[ch] + 1) / 3);
            palette[3][ch] = static_cast<std::uint8_t>((c0[ch] + 2 * c1[ch] + 1) / 3);
        }
        palette[2][3] = palette[3][3] = 255;
    } else {
        for (std::size_t ch = 0; ch < 3; ++ch) palette[2][ch] = static_cast<std::uint8_t>((c0[ch] + c1[ch]) / 2);
        palette[2][3] = 255;
        palette[3] = {0, 0, 0, 0};
    }
    const std::uint64_t indices = ReadLe(p + 4, 4);
    for (std::size_t i = 0; i < 16; ++i) out[i] = palette[(indices >> (2 * i)) & 3];
}

void DecodeExplicitAlpha(const std::uint8_t* p, Block& out) {
    const std::uint64_t bits = ReadLe(p, 8);
    for (std::size_t i = 0; i < 16; ++i) out[i][3] = static_cast<std::uint8_t>(((bits >> (4 * i)) & 15) * 17);
}

void DecodeInterpolatedAlpha(const std::uint8_t* p, Block& out) {
    const std::uint32_t a0 = p[0];
    const std::uint32_t a1 = p[1];
    std::array<std::uint8_t, 8> palette{static_cast<std::uint8_t>(a0), static_cast<std::uint8_t>(a1)};
    if (a0 > a1) {
        for (std::uint32_t i = 1; i <= 6; ++i)
            palette[i + 1] = static_cast<std::uint8_t>(((7 - i) * a0 + i * a1 + 3) / 7);
    } else {
        for (std::uint32_t i = 1; i <= 4; ++i)
            palette[i + 1] = static_cast<std::uint8_t>(((5 - i) * a0 + i * a1 + 2) / 5);
        palette[6] = 0;
        palette[7] = 255;
    }
    const std::uint64_t indices = ReadLe(p + 2, 6);
    for (std::size_t i = 0; i < 16; ++i) out[i][3] = palette[(indices >> (3 * i)) & 7];
}

void DecodeBlock(TexelLayout layout, const std::uint8_t* p, Block& out) {
    switch (layout) {
    case TexelLayout::kBc1: DecodeColour(p, false, out); return;
    case TexelLayout::kBc2:
        DecodeColour(p + 8, true, out);
        DecodeExplicitAlpha(p, out);
        return;
    case TexelLayout::kBc3:
        DecodeColour(p + 8, true, out);
        DecodeInterpolatedAlpha(p, out);
        return;
    default: return;
    }
}

}

bool IsBlockCompressed(TexelLayout layout) {
    return layout == TexelLayout::kBc1 || layout == TexelLayout::kBc2 || layout == TexelLayout::kBc3;
}

std::size_t BlockBytes(TexelLayout layout) {
    switch (layout) {
    case TexelLayout::kBc1: return 8;
    case TexelLayout::kBc2:
    case TexelLayout::kBc3: return 16;
    default: return 4;
    }
}

std::size_t RowBytes(TexelLayout layout, std::uint32_t width) {
    if (!IsBlockCompressed(layout)) return std::size_t{width} * 4;
    return std::size_t{(width + 3) / 4} * BlockBytes(layout);
}

std::uint32_t Rows(TexelLayout layout, std::uint32_t height) {
    return IsBlockCompressed(layout) ? (height + 3) / 4 : height;
}

bool DecodeBlocks(TexelLayout layout, std::uint32_t width, std::uint32_t height, const std::uint8_t* blocks,
                  std::size_t pitch, std::uint8_t* rgba) {
    if (!IsBlockCompressed(layout) || blocks == nullptr || rgba == nullptr || pitch < RowBytes(layout, width)) {
        return false;
    }
    const std::size_t block_bytes = BlockBytes(layout);
    Block block{};
    for (std::uint32_t by = 0; by < Rows(layout, height); ++by) {
        const std::uint8_t* row = blocks + by * pitch;
        for (std::uint32_t bx = 0; bx < (width + 3) / 4; ++bx) {
            DecodeBlock(layout, row + bx * block_bytes, block);
            for (std::uint32_t y = 0; y < 4 && by * 4 + y < height; ++y) {
                for (std::uint32_t x = 0; x < 4 && bx * 4 + x < width; ++x) {
                    const std::size_t at = (std::size_t{by * 4 + y} * width + bx * 4 + x) * 4;
                    std::memcpy(rgba + at, block[y * 4 + x].data(), 4);
                }
            }
        }
    }
    return true;
}

std::optional<RgbaImage> ToRgba(TexelLayout layout, std::uint32_t width, std::uint32_t height,
                                const std::uint8_t* bytes, std::size_t pitch) {
    if (bytes == nullptr || width == 0 || height == 0 || pitch < RowBytes(layout, width)) return std::nullopt;
    RgbaImage image{width, height, std::vector<std::uint8_t>(std::size_t{width} * height * 4)};
    if (IsBlockCompressed(layout)) {
        if (!DecodeBlocks(layout, width, height, bytes, pitch, image.pixels.data())) return std::nullopt;
        return image;
    }
    const std::size_t row_bytes = std::size_t{width} * 4;
    for (std::uint32_t y = 0; y < height; ++y) {
        std::uint8_t* out = image.pixels.data() + y * row_bytes;
        std::memcpy(out, bytes + y * pitch, row_bytes);
        if (layout == TexelLayout::kBgra8) {
            for (std::size_t x = 0; x < row_bytes; x += 4) std::swap(out[x], out[x + 2]);
        }
    }
    return image;
}

}
