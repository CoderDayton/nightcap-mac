// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_GPU_USE_H_
#define NIGHTCAP_GRAPHICS_GPU_USE_H_

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>

namespace nightcap::graphics {

// A submission, told by the timeline value or the fence it signals. Its owner waits for its submissions before it goes,
// so one without an owner is over.
struct GpuUse {
    VkSemaphore timeline = VK_NULL_HANDLE;
    std::uint64_t value = 0;
    VkFence fence = VK_NULL_HANDLE;
    std::weak_ptr<const void> owner;

    VkResult Wait(VkDevice device, std::uint64_t timeout_ns) const {
        const std::shared_ptr<const void> alive = owner.lock();
        if (alive == nullptr) return VK_SUCCESS;
        if (fence != VK_NULL_HANDLE) return vkWaitForFences(device, 1, &fence, VK_TRUE, timeout_ns);
        VkSemaphoreWaitInfo wait{};
        wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO;
        wait.semaphoreCount = 1;
        wait.pSemaphores = &timeline;
        wait.pValues = &value;
        return vkWaitSemaphores(device, &wait, timeout_ns);
    }
};

}

#endif
