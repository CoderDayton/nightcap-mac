// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_METAL_PIXEL_FORMAT_H_
#define NIGHTCAP_METAL_PIXEL_FORMAT_H_

#include <vulkan/vulkan.h>

#include <cstdint>
#include <optional>

namespace nightcap::metal {

inline constexpr std::uint64_t kPixelFormatBGRA8Unorm = 80;
inline constexpr std::uint64_t kPixelFormatBC1RGBA = 130;
inline constexpr std::uint64_t kPixelFormatDepth24UnormStencil8 = 255;

struct PixelFormat {
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageAspectFlags aspects = VK_IMAGE_ASPECT_COLOR_BIT;
    // Block size in pixels and bytes; 1x1 for uncompressed formats.
    std::uint8_t block_width = 1;
    std::uint8_t block_height = 1;
    std::uint8_t block_bytes = 0;
    // Metal's A8Unorm is stored as R8 and read back through a swizzled view.
    bool alpha_in_red = false;
};

// The Vulkan side of an MTLPixelFormat, or nothing for a format Vulkan on
// desktop GPUs has no equivalent of (PVRTC, the extended-range formats).
std::optional<PixelFormat> FindPixelFormat(std::uint64_t mtl_pixel_format);

// The MTLPixelFormat that names `format`: the lowest-numbered one that is
// not a swizzled view of it.
std::optional<std::uint64_t> FindMetalFormat(VkFormat format);

std::uint64_t LevelBytes(const PixelFormat& format, std::uint32_t width, std::uint32_t height);

}

#endif
