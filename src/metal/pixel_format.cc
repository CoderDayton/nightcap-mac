// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/metal/pixel_format.h"

#include <cstddef>
#include <iterator>

namespace nightcap::metal {
namespace {

constexpr VkImageAspectFlags kColor = VK_IMAGE_ASPECT_COLOR_BIT;
constexpr VkImageAspectFlags kDepth = VK_IMAGE_ASPECT_DEPTH_BIT;
constexpr VkImageAspectFlags kStencil = VK_IMAGE_ASPECT_STENCIL_BIT;

struct Entry {
    std::uint16_t mtl;
    VkFormat format;
    std::uint8_t bytes;  // per pixel, or per block for a compressed format
    std::uint8_t block_width = 1;
    std::uint8_t block_height = 1;
    VkImageAspectFlags aspects = kColor;
};

// Sorted by Metal value. ASTC sizes are WxH blocks of 16 bytes.
constexpr std::uint16_t kA8Unorm = 1;

constexpr Entry kFormats[] = {
    {1, VK_FORMAT_R8_UNORM, 1},  // A8Unorm, see alpha_in_red
    {10, VK_FORMAT_R8_UNORM, 1},
    {11, VK_FORMAT_R8_SRGB, 1},
    {12, VK_FORMAT_R8_SNORM, 1},
    {13, VK_FORMAT_R8_UINT, 1},
    {14, VK_FORMAT_R8_SINT, 1},
    {20, VK_FORMAT_R16_UNORM, 2},
    {22, VK_FORMAT_R16_SNORM, 2},
    {23, VK_FORMAT_R16_UINT, 2},
    {24, VK_FORMAT_R16_SINT, 2},
    {25, VK_FORMAT_R16_SFLOAT, 2},
    {30, VK_FORMAT_R8G8_UNORM, 2},
    {31, VK_FORMAT_R8G8_SRGB, 2},
    {32, VK_FORMAT_R8G8_SNORM, 2},
    {33, VK_FORMAT_R8G8_UINT, 2},
    {34, VK_FORMAT_R8G8_SINT, 2},
    {40, VK_FORMAT_R5G6B5_UNORM_PACK16, 2},
    {41, VK_FORMAT_R5G5B5A1_UNORM_PACK16, 2},
    {42, VK_FORMAT_R4G4B4A4_UNORM_PACK16, 2},
    {43, VK_FORMAT_A1R5G5B5_UNORM_PACK16, 2},
    {53, VK_FORMAT_R32_UINT, 4},
    {54, VK_FORMAT_R32_SINT, 4},
    {55, VK_FORMAT_R32_SFLOAT, 4},
    {60, VK_FORMAT_R16G16_UNORM, 4},
    {62, VK_FORMAT_R16G16_SNORM, 4},
    {63, VK_FORMAT_R16G16_UINT, 4},
    {64, VK_FORMAT_R16G16_SINT, 4},
    {65, VK_FORMAT_R16G16_SFLOAT, 4},
    {70, VK_FORMAT_R8G8B8A8_UNORM, 4},
    {71, VK_FORMAT_R8G8B8A8_SRGB, 4},
    {72, VK_FORMAT_R8G8B8A8_SNORM, 4},
    {73, VK_FORMAT_R8G8B8A8_UINT, 4},
    {74, VK_FORMAT_R8G8B8A8_SINT, 4},
    {80, VK_FORMAT_B8G8R8A8_UNORM, 4},
    {81, VK_FORMAT_B8G8R8A8_SRGB, 4},
    {90, VK_FORMAT_A2B10G10R10_UNORM_PACK32, 4},
    {91, VK_FORMAT_A2B10G10R10_UINT_PACK32, 4},
    {92, VK_FORMAT_B10G11R11_UFLOAT_PACK32, 4},
    {93, VK_FORMAT_E5B9G9R9_UFLOAT_PACK32, 4},
    {94, VK_FORMAT_A2R10G10B10_UNORM_PACK32, 4},
    {103, VK_FORMAT_R32G32_UINT, 8},
    {104, VK_FORMAT_R32G32_SINT, 8},
    {105, VK_FORMAT_R32G32_SFLOAT, 8},
    {110, VK_FORMAT_R16G16B16A16_UNORM, 8},
    {112, VK_FORMAT_R16G16B16A16_SNORM, 8},
    {113, VK_FORMAT_R16G16B16A16_UINT, 8},
    {114, VK_FORMAT_R16G16B16A16_SINT, 8},
    {115, VK_FORMAT_R16G16B16A16_SFLOAT, 8},
    {123, VK_FORMAT_R32G32B32A32_UINT, 16},
    {124, VK_FORMAT_R32G32B32A32_SINT, 16},
    {125, VK_FORMAT_R32G32B32A32_SFLOAT, 16},
    {130, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 8, 4, 4},
    {131, VK_FORMAT_BC1_RGBA_SRGB_BLOCK, 8, 4, 4},
    {132, VK_FORMAT_BC2_UNORM_BLOCK, 16, 4, 4},
    {133, VK_FORMAT_BC2_SRGB_BLOCK, 16, 4, 4},
    {134, VK_FORMAT_BC3_UNORM_BLOCK, 16, 4, 4},
    {135, VK_FORMAT_BC3_SRGB_BLOCK, 16, 4, 4},
    {140, VK_FORMAT_BC4_UNORM_BLOCK, 8, 4, 4},
    {141, VK_FORMAT_BC4_SNORM_BLOCK, 8, 4, 4},
    {142, VK_FORMAT_BC5_UNORM_BLOCK, 16, 4, 4},
    {143, VK_FORMAT_BC5_SNORM_BLOCK, 16, 4, 4},
    {150, VK_FORMAT_BC6H_SFLOAT_BLOCK, 16, 4, 4},
    {151, VK_FORMAT_BC6H_UFLOAT_BLOCK, 16, 4, 4},
    {152, VK_FORMAT_BC7_UNORM_BLOCK, 16, 4, 4},
    {153, VK_FORMAT_BC7_SRGB_BLOCK, 16, 4, 4},
    {170, VK_FORMAT_EAC_R11_UNORM_BLOCK, 8, 4, 4},
    {172, VK_FORMAT_EAC_R11_SNORM_BLOCK, 8, 4, 4},
    {174, VK_FORMAT_EAC_R11G11_UNORM_BLOCK, 16, 4, 4},
    {176, VK_FORMAT_EAC_R11G11_SNORM_BLOCK, 16, 4, 4},
    {178, VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK, 16, 4, 4},
    {179, VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK, 16, 4, 4},
    {180, VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK, 8, 4, 4},
    {181, VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK, 8, 4, 4},
    {182, VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK, 8, 4, 4},
    {183, VK_FORMAT_ETC2_R8G8B8A1_SRGB_BLOCK, 8, 4, 4},
    {186, VK_FORMAT_ASTC_4x4_SRGB_BLOCK, 16, 4, 4},
    {187, VK_FORMAT_ASTC_5x4_SRGB_BLOCK, 16, 5, 4},
    {188, VK_FORMAT_ASTC_5x5_SRGB_BLOCK, 16, 5, 5},
    {189, VK_FORMAT_ASTC_6x5_SRGB_BLOCK, 16, 6, 5},
    {190, VK_FORMAT_ASTC_6x6_SRGB_BLOCK, 16, 6, 6},
    {192, VK_FORMAT_ASTC_8x5_SRGB_BLOCK, 16, 8, 5},
    {193, VK_FORMAT_ASTC_8x6_SRGB_BLOCK, 16, 8, 6},
    {194, VK_FORMAT_ASTC_8x8_SRGB_BLOCK, 16, 8, 8},
    {195, VK_FORMAT_ASTC_10x5_SRGB_BLOCK, 16, 10, 5},
    {196, VK_FORMAT_ASTC_10x6_SRGB_BLOCK, 16, 10, 6},
    {197, VK_FORMAT_ASTC_10x8_SRGB_BLOCK, 16, 10, 8},
    {198, VK_FORMAT_ASTC_10x10_SRGB_BLOCK, 16, 10, 10},
    {199, VK_FORMAT_ASTC_12x10_SRGB_BLOCK, 16, 12, 10},
    {200, VK_FORMAT_ASTC_12x12_SRGB_BLOCK, 16, 12, 12},
    {204, VK_FORMAT_ASTC_4x4_UNORM_BLOCK, 16, 4, 4},
    {205, VK_FORMAT_ASTC_5x4_UNORM_BLOCK, 16, 5, 4},
    {206, VK_FORMAT_ASTC_5x5_UNORM_BLOCK, 16, 5, 5},
    {207, VK_FORMAT_ASTC_6x5_UNORM_BLOCK, 16, 6, 5},
    {208, VK_FORMAT_ASTC_6x6_UNORM_BLOCK, 16, 6, 6},
    {210, VK_FORMAT_ASTC_8x5_UNORM_BLOCK, 16, 8, 5},
    {211, VK_FORMAT_ASTC_8x6_UNORM_BLOCK, 16, 8, 6},
    {212, VK_FORMAT_ASTC_8x8_UNORM_BLOCK, 16, 8, 8},
    {213, VK_FORMAT_ASTC_10x5_UNORM_BLOCK, 16, 10, 5},
    {214, VK_FORMAT_ASTC_10x6_UNORM_BLOCK, 16, 10, 6},
    {215, VK_FORMAT_ASTC_10x8_UNORM_BLOCK, 16, 10, 8},
    {216, VK_FORMAT_ASTC_10x10_UNORM_BLOCK, 16, 10, 10},
    {217, VK_FORMAT_ASTC_12x10_UNORM_BLOCK, 16, 12, 10},
    {218, VK_FORMAT_ASTC_12x12_UNORM_BLOCK, 16, 12, 12},
    {222, VK_FORMAT_ASTC_4x4_SFLOAT_BLOCK, 16, 4, 4},
    {223, VK_FORMAT_ASTC_5x4_SFLOAT_BLOCK, 16, 5, 4},
    {224, VK_FORMAT_ASTC_5x5_SFLOAT_BLOCK, 16, 5, 5},
    {225, VK_FORMAT_ASTC_6x5_SFLOAT_BLOCK, 16, 6, 5},
    {226, VK_FORMAT_ASTC_6x6_SFLOAT_BLOCK, 16, 6, 6},
    {228, VK_FORMAT_ASTC_8x5_SFLOAT_BLOCK, 16, 8, 5},
    {229, VK_FORMAT_ASTC_8x6_SFLOAT_BLOCK, 16, 8, 6},
    {230, VK_FORMAT_ASTC_8x8_SFLOAT_BLOCK, 16, 8, 8},
    {231, VK_FORMAT_ASTC_10x5_SFLOAT_BLOCK, 16, 10, 5},
    {232, VK_FORMAT_ASTC_10x6_SFLOAT_BLOCK, 16, 10, 6},
    {233, VK_FORMAT_ASTC_10x8_SFLOAT_BLOCK, 16, 10, 8},
    {234, VK_FORMAT_ASTC_10x10_SFLOAT_BLOCK, 16, 10, 10},
    {235, VK_FORMAT_ASTC_12x10_SFLOAT_BLOCK, 16, 12, 10},
    {236, VK_FORMAT_ASTC_12x12_SFLOAT_BLOCK, 16, 12, 12},
    {240, VK_FORMAT_G8B8G8R8_422_UNORM, 4, 2, 1},
    {241, VK_FORMAT_B8G8R8G8_422_UNORM, 4, 2, 1},
    {250, VK_FORMAT_D16_UNORM, 2, 1, 1, kDepth},
    {252, VK_FORMAT_D32_SFLOAT, 4, 1, 1, kDepth},
    {253, VK_FORMAT_S8_UINT, 1, 1, 1, kStencil},
    {255, VK_FORMAT_D24_UNORM_S8_UINT, 4, 1, 1, kDepth | kStencil},
    {260, VK_FORMAT_D32_SFLOAT_S8_UINT, 5, 1, 1, kDepth | kStencil},
    {261, VK_FORMAT_D32_SFLOAT_S8_UINT, 5, 1, 1, kStencil},
    {262, VK_FORMAT_D24_UNORM_S8_UINT, 4, 1, 1, kStencil},
};

}  // namespace

std::optional<PixelFormat> FindPixelFormat(std::uint64_t mtl_pixel_format) {
    std::size_t low = 0;
    std::size_t high = std::size(kFormats);
    while (low < high) {
        const std::size_t middle = low + (high - low) / 2;
        if (kFormats[middle].mtl < mtl_pixel_format) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    if (low == std::size(kFormats) || kFormats[low].mtl != mtl_pixel_format) return std::nullopt;
    const Entry& entry = kFormats[low];
    PixelFormat out;
    out.format = entry.format;
    out.aspects = entry.aspects;
    out.block_width = entry.block_width;
    out.block_height = entry.block_height;
    out.block_bytes = entry.bytes;
    out.alpha_in_red = entry.mtl == kA8Unorm;
    return out;
}

std::optional<std::uint64_t> FindMetalFormat(VkFormat format) {
    for (const Entry& entry : kFormats) {
        if (entry.format == format && entry.mtl != kA8Unorm) return entry.mtl;
    }
    return std::nullopt;
}

std::uint64_t LevelBytes(const PixelFormat& format, std::uint32_t width, std::uint32_t height) {
    const std::uint64_t columns = (std::uint64_t{width} + format.block_width - 1) / format.block_width;
    const std::uint64_t rows = (std::uint64_t{height} + format.block_height - 1) / format.block_height;
    return columns * rows * format.block_bytes;
}

}  // namespace nightcap::metal
