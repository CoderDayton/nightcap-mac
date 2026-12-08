// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_VULKAN_GPUS_H_
#define NIGHTCAP_GRAPHICS_VULKAN_GPUS_H_

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/graphics/gpu_value.h"

namespace nightcap::graphics {

// Vulkan 1.3, spelled out because the header's macros use C casts.
inline constexpr std::uint32_t kVulkanApiVersion = (1U << 22) | (3U << 12);

// What device selection looks at, so it can be tested without a GPU.
struct DeviceCandidate {
    std::string name;
    VkPhysicalDeviceType type = VK_PHYSICAL_DEVICE_TYPE_OTHER;
    std::uint32_t api_version = 0;
    // The device UUID in lowercase hex; the same across processes and reboots.
    std::string id;
    std::string pci;
    // Dynamic rendering, synchronization2, a graphics queue and the swapchain
    // extension.
    bool usable = false;
};

// The usable candidate to render on, `wanted` being a graphics.gpu value: the
// one with its name and id, else the one with its name, else, for a name
// without an id, the first whose name contains it (case-sensitive), else
// discrete before integrated before virtual before CPU. A CPU renderer never
// matches by name, as Settings never lists one. Earlier wins a tie.
// Whether `asked` names this candidate: its name and id, or for a name alone, a name containing it.
bool Names(const DeviceCandidate& candidate, const GpuValue& asked);

std::optional<std::size_t> PickDevice(std::span<const DeviceCandidate> candidates, std::string_view wanted = {});

DeviceCandidate Describe(VkPhysicalDevice device);
std::optional<std::uint32_t> GraphicsQueueFamily(VkPhysicalDevice device);
bool HasExtension(VkPhysicalDevice device, const char* name);

// Twins are labelled by PCI slot.
struct GpuChoice {
    std::string value;
    std::string label;
};

std::vector<GpuChoice> GpuChoices(std::span<const DeviceCandidate> candidates);

// Keeps the NVIDIA driver loaded once an instance has loaded it, so
// vkDestroyInstance doesn't unload it.
void PinNvidiaDriver();

// Every GPU the Vulkan loader offers, from an instance of its own.
Result<std::vector<DeviceCandidate>> ListGpus();

}

#endif
