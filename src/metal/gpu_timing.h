// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

#include "nightcap/graphics/vulkan_device.h"

// GPU time from timestamp queries, logged as [gpu] lines every
// NIGHTCAP_GPU_REPORT seconds. Off, none of it records anything.
namespace nightcap::metal::gpu_timing {

// Character motion runs inside the upscale; its end is written only when it drew.
enum Mark : std::uint32_t { kBufferStart, kBufferEnd, kUpscaleStart, kUpscaleEnd, kMotionStart, kMotionEnd, kMarks };

// A pool of kMarks queries for one command buffer, or null when off or the
// queue has no timestamps.
VkQueryPool MakePool(const graphics::VulkanDevice& device);
void Begin(VkCommandBuffer commands, VkQueryPool pool);
void Write(VkCommandBuffer commands, VkQueryPool pool, Mark mark);
// After the buffer's fence; `frame` when it presented.
void Collect(VkDevice device, VkQueryPool pool, bool frame);

// Loose timestamps for the pass trace, whatever NIGHTCAP_GPU_REPORT says:
// a reset pool of `count`, or null when the queue has none. Reset outside
// a render pass.
VkQueryPool MakeStamps(const graphics::VulkanDevice& device, VkCommandBuffer commands, std::uint32_t count);
// After everything recorded before it.
void Stamp(VkCommandBuffer commands, VkQueryPool pool, std::uint32_t index);
// Milliseconds between two of the pool's raw timestamps.
double Milliseconds(const graphics::VulkanDevice& device, std::uint64_t start, std::uint64_t end);

}
