// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_PRESENT_SCALER_H_
#define NIGHTCAP_GRAPHICS_PRESENT_SCALER_H_

#include <vulkan/vulkan.h>

#include <memory>
#include <span>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/graphics/gpu_use.h"
#include "nightcap/graphics/vulkan_device.h"
#include "nightcap/graphics/vulkan_swapchain.h"

struct VmaAllocation_T;

namespace nightcap::graphics {

// For a surface that fixes its own size (X11): the client draws each frame into an image of the size it
// asked for, which is then scaled into the window's image as it is presented.
class PresentScaler final {
public:
    struct Target {
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkExtent2D extent{};
    };

    // Fails when the swapchain's images cannot be blitted to.
    static Result<std::unique_ptr<PresentScaler>> Create(const VulkanDevice& device, const VulkanSwapchain& swapchain);
    ~PresentScaler();

    PresentScaler(const PresentScaler&) = delete;
    PresentScaler& operator=(const PresentScaler&) = delete;

    // The image frame's client draws into, size by size. It ends in PRESENT_SRC layout, as a drawable does.
    Result<Target> TargetFor(const VulkanSwapchain::Frame& frame, VkExtent2D size);
    // Scales that image into frame's after frame.rendered; the present waits on the semaphore returned. `after` runs
    // in the same submission: it takes frame's image in COLOR_ATTACHMENT_OPTIMAL and leaves it in PRESENT_SRC.
    Result<VkSemaphore> Scale(const VulkanSwapchain::Frame& frame, std::span<const VkCommandBuffer> after = {});
    // The last Scale that worked for the frame's index.
    GpuUse LastUse(std::uint32_t index) const { return slots_[index].use; }

private:
    struct Slot {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        std::shared_ptr<const void> fence_lives;
        GpuUse use;
        VkSemaphore done = VK_NULL_HANDLE;
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation_T* memory = nullptr;
        VkImageView view = VK_NULL_HANDLE;
        VkExtent2D extent{};
        VkFormat format = VK_FORMAT_UNDEFINED;
    };

    explicit PresentScaler(const VulkanDevice& device) : device_(device) {}

    Result<Slot*> EnsureSlot(std::uint32_t index);
    void DestroyImage(Slot& slot);

    const VulkanDevice& device_;
    VkCommandPool command_pool_ = VK_NULL_HANDLE;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    VkFilter filter_ = VK_FILTER_LINEAR;
    std::vector<Slot> slots_;
};

}  // namespace nightcap::graphics

#endif
