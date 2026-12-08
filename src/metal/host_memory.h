// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_METAL_HOST_MEMORY_H_
#define NIGHTCAP_METAL_HOST_MEMORY_H_

#include <vulkan/vulkan.h>

#include <cstdint>

#include "nightcap/base/result.h"
#include "nightcap/graphics/vulkan_device.h"

namespace nightcap::metal {

inline constexpr VkBufferUsageFlags kBufferUsage =
    VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
    VK_BUFFER_USAGE_TRANSFER_DST_BIT;

// Large shared buffers start as anonymous memory, as on a Mac: only the
// pages written cost anything. The GPU takes the pages in place the first
// time it uses the buffer.
struct HostPages {
    void* pointer = nullptr;
    std::uint64_t size = 0;
};
struct HostImport {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
};

// Zeroed pages, `length` rounded up to the import alignment.
Result<HostPages> MapHostPages(const graphics::VulkanDevice& vulkan, std::uint64_t length);
void UnmapHostPages(HostPages pages);
Result<HostImport> ImportHostPages(const graphics::VulkanDevice& vulkan, HostPages pages);
void ReleaseHostImport(const graphics::VulkanDevice& vulkan, HostImport import);

// Tried on a real page at startup, so a driver that refuses imports is found then, not mid-game.
bool CanImportHostPages(const graphics::VulkanDevice& vulkan);

}

#endif
