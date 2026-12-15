// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dds_io.h"

#include <array>
#include <fstream>
#include <optional>
#include <vector>

#include "bc_decode.h"

namespace nightcap::graphics::texture {
namespace {

constexpr std::size_t kHeaderBytes = 128;
constexpr std::size_t kDx10Bytes = 20;
constexpr std::uint32_t kFourCcFlag = 0x4;
constexpr std::uint32_t kRgbFlag = 0x40;
constexpr std::uint32_t kAlphaFlag = 0x1;

std::uint32_t Le32(const std::uint8_t* p) {
    return std::uint32_t{p[0]} | (std::uint32_t{p[1]} << 8) | (std::uint32_t{p[2]} << 16) | (std::uint32_t{p[3]} << 24);
}

constexpr std::uint32_t FourCc(const char (&code)[5]) {
    return std::uint32_t(static_cast<std::uint8_t>(code[0])) |
           (std::uint32_t(static_cast<std::uint8_t>(code[1])) << 8) |
           (std::uint32_t(static_cast<std::uint8_t>(code[2])) << 16) |
           (std::uint32_t(static_cast<std::uint8_t>(code[3])) << 24);
}

std::optional<TexelLayout> Dx10Layout(std::uint32_t format) {
    switch (format) {
    case 71:
    case 72: return TexelLayout::kBc1;
    case 74:
    case 75: return TexelLayout::kBc2;
    case 77:
    case 78: return TexelLayout::kBc3;
    case 28:
    case 29: return TexelLayout::kRgba8;
    case 87:
    case 91: return TexelLayout::kBgra8;
    default: return std::nullopt;
    }
}

}

Result<RgbaImage> ReadDds(const std::filesystem::path& path) {
    const std::string name = path.filename().string();
    std::ifstream in(path, std::ios::binary);
    std::array<std::uint8_t, kHeaderBytes + kDx10Bytes> head{};
    in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(kHeaderBytes));
    if (!in || Le32(head.data()) != FourCc("DDS ") || Le32(&head[4]) != 124) return fail(name + " is not a DDS image.");
    const std::uint32_t height = Le32(&head[12]);
    const std::uint32_t width = Le32(&head[16]);
    if (width == 0 || height == 0 || width > kMaxDdsSide || height > kMaxDdsSide) {
        return fail(name + " has an unsupported size.");
    }
    const std::uint32_t flags = Le32(&head[80]);
    const std::uint32_t four_cc = Le32(&head[84]);
    std::optional<TexelLayout> layout;
    if ((flags & kFourCcFlag) != 0) {
        if (four_cc == FourCc("DXT1")) layout = TexelLayout::kBc1;
        if (four_cc == FourCc("DXT2") || four_cc == FourCc("DXT3")) layout = TexelLayout::kBc2;
        if (four_cc == FourCc("DXT4") || four_cc == FourCc("DXT5")) layout = TexelLayout::kBc3;
        if (four_cc == FourCc("DX10")) {
            in.read(reinterpret_cast<char*>(&head[kHeaderBytes]), static_cast<std::streamsize>(kDx10Bytes));
            if (!in) return fail(name + " is a damaged DDS image.");
            layout = Dx10Layout(Le32(&head[kHeaderBytes]));
        }
    } else if ((flags & kRgbFlag) != 0 && Le32(&head[88]) == 32) {
        const std::uint32_t red = Le32(&head[92]);
        const std::uint32_t blue = Le32(&head[100]);
        if (red == 0x000000FF && blue == 0x00FF0000) layout = TexelLayout::kRgba8;
        if (red == 0x00FF0000 && blue == 0x000000FF) layout = TexelLayout::kBgra8;
    }
    if (!layout) return fail(name + " uses a DDS format Nightcap cannot read.");

    const std::size_t pitch = RowBytes(*layout, width);
    const std::size_t bytes = pitch * Rows(*layout, height);
    std::vector<std::uint8_t> data(bytes);
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(bytes));
    if (!in) return fail(name + " is a damaged DDS image.");
    std::optional<RgbaImage> image = ToRgba(*layout, width, height, data.data(), pitch);
    if (!image) return fail(name + " is a damaged DDS image.");
    if (*layout == TexelLayout::kBgra8 || *layout == TexelLayout::kRgba8) {
        const bool has_alpha = (flags & kAlphaFlag) != 0 || (flags & kFourCcFlag) != 0;
        if (!has_alpha) {
            for (std::size_t at = 3; at < image->pixels.size(); at += 4) image->pixels[at] = 255;
        }
    }
    return std::move(*image);
}

}
