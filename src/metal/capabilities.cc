// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/metal/capabilities.h"

#include <algorithm>
#include <bit>

namespace nightcap::metal {
namespace {

bool SamplesAndRenders(VkPhysicalDevice device, VkFormat format, VkFormatFeatureFlags wanted) {
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(device, format, &properties);
    return (properties.optimalTilingFeatures & wanted) == wanted;
}

}  // namespace

DeviceCapabilities QueryCapabilities(VkPhysicalDevice physical_device) {
    VkPhysicalDeviceMaintenance3Properties maintenance3{};
    maintenance3.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES;
    VkPhysicalDeviceProperties2 properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties.pNext = &maintenance3;
    vkGetPhysicalDeviceProperties2(physical_device, &properties);
    VkPhysicalDeviceFeatures features{};
    vkGetPhysicalDeviceFeatures(physical_device, &features);
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(physical_device, &memory);

    DeviceCapabilities out;
    out.name = properties.properties.deviceName;
    const VkPhysicalDeviceType type = properties.properties.deviceType;
    out.low_power = type == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
    out.unified_memory = type == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU || type == VK_PHYSICAL_DEVICE_TYPE_CPU;
    out.depth24_stencil8 =
        SamplesAndRenders(physical_device, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT);
    out.bc_textures = features.textureCompressionBC == VK_TRUE;
    const VkPhysicalDeviceLimits& limits = properties.properties.limits;
    out.sample_counts = limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts &
                        limits.framebufferStencilSampleCounts;

    out.uniform_blocks =
        std::min(limits.maxDescriptorSetUniformBuffersDynamic, limits.maxPerStageDescriptorUniformBuffers);
    out.uniform_bytes = limits.maxUniformBufferRange;
    out.uniform_alignment = static_cast<std::uint32_t>(limits.minUniformBufferOffsetAlignment);

    // The largest heap the GPU owns; on shared memory that is the system's.
    std::uint64_t largest_heap = 0;
    for (std::uint32_t i = 0; i < memory.memoryHeapCount; ++i) {
        const bool device_local = (memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
        if (device_local) largest_heap = std::max<std::uint64_t>(largest_heap, memory.memoryHeaps[i].size);
    }
    out.recommended_working_set = largest_heap;
    out.max_buffer_length = std::min<std::uint64_t>(maintenance3.maxMemoryAllocationSize, largest_heap);
    return out;
}

bool SupportsFeatureSet(std::uint64_t feature_set) { return feature_set >= 10000 && feature_set <= 10005; }

bool SupportsFamily(std::uint64_t family) {
    constexpr std::uint64_t kCommon1 = 3001, kCommon3 = 3003, kMac1 = 2001, kMac2 = 2002;
    return (family >= kCommon1 && family <= kCommon3) || family == kMac1 || family == kMac2;
}

bool SupportsSampleCount(const DeviceCapabilities& capabilities, std::uint64_t count) {
    if (count == 0 || count > 64 || !std::has_single_bit(count)) return false;
    return (capabilities.sample_counts & static_cast<VkSampleCountFlags>(count)) != 0;
}

}  // namespace nightcap::metal
