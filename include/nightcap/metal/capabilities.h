// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_METAL_CAPABILITIES_H_
#define NIGHTCAP_METAL_CAPABILITIES_H_

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>

namespace nightcap::metal {

// What MTLDevice's queries answer from. Nightcap presents an Intel Mac, so
// the Apple-silicon GPU families are never supported.
struct DeviceCapabilities {
    std::string name;
    bool low_power = false;
    bool unified_memory = false;
    bool depth24_stencil8 = false;
    bool bc_textures = false;
    VkSampleCountFlags sample_counts = VK_SAMPLE_COUNT_1_BIT;
    std::uint64_t max_buffer_length = 0;
    std::uint64_t recommended_working_set = 0;
    // Uniform blocks one pipeline may bind at an offset of their own, how large, and what divides the offset.
    std::uint32_t uniform_blocks = 0;
    std::uint32_t uniform_bytes = 0;
    std::uint32_t uniform_alignment = 256;
};

DeviceCapabilities QueryCapabilities(VkPhysicalDevice physical_device);

// MTLFeatureSet: the macOS sets (10000 to 10005) and nothing else.
bool SupportsFeatureSet(std::uint64_t feature_set);
// MTLGPUFamily: Common1 to Common3, Mac1 and Mac2.
bool SupportsFamily(std::uint64_t family);
// A power of two that color and depth attachments can both use.
bool SupportsSampleCount(const DeviceCapabilities& capabilities, std::uint64_t count);

}

#endif
