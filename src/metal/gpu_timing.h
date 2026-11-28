// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

#include "nightcap/graphics/vulkan_device.h"

// GPU time from timestamp queries, logged as [gpu] lines every
// NIGHTCAP_GPU_REPORT seconds. Off, none of it records anything.
namespace nightcap::metal::gpu_timing {

enum Mark : std::uint32_t { kBufferStart, kBufferEnd, kUpscaleStart, kUpscaleEnd, kMarks };

// A pool of kMarks queries for one command buffer, or null when off or the
// queue has no timestamps.
VkQueryPool MakePool(const graphics::VulkanDevice& device);
void Begin(VkCommandBuffer commands, VkQueryPool pool);
void Write(VkCommandBuffer commands, VkQueryPool pool, Mark mark);
// After the buffer's fence; `frame` when it presented.
void Collect(VkDevice device, VkQueryPool pool, bool frame);

}
