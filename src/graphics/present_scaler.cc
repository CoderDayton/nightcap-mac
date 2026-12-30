// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/present_scaler.h"

#include <vk_mem_alloc.h>

#include <cstdint>

namespace nightcap::graphics {
namespace {

constexpr std::uint64_t kFenceTimeoutNs = 1'000'000'000ULL;

void Barrier(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags2 src_access,
             VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access) {
    VkImageMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
    barrier.srcAccessMask = src_access;
    barrier.dstStageMask = dst_stage;
    barrier.dstAccessMask = dst_access;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
}

// The filter a blit between images of format can use.
Result<VkFilter> BlitFilter(VkPhysicalDevice physical, VkFormat format) {
    VkFormatProperties features{};
    vkGetPhysicalDeviceFormatProperties(physical, format, &features);
    constexpr VkFormatFeatureFlags kBlit = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
    if ((features.optimalTilingFeatures & kBlit) != kBlit) return fail("the window's format cannot be scaled");
    return (features.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0
               ? VK_FILTER_LINEAR
               : VK_FILTER_NEAREST;
}

}  // namespace

Result<std::unique_ptr<PresentScaler>> PresentScaler::Create(const VulkanDevice& device,
                                                             const VulkanSwapchain& swapchain) {
    if ((swapchain.usage() & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0) {
        return fail("the window's images cannot be copied to");
    }
    NIGHTCAP_TRY(filter, BlitFilter(device.physical_device(), swapchain.format()));
    std::unique_ptr<PresentScaler> out(new PresentScaler(device));
    out->format_ = swapchain.format();
    out->filter_ = filter;
    VkCommandPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool.queueFamilyIndex = device.queue_family();
    if (const VkResult result = vkCreateCommandPool(device.device(), &pool, nullptr, &out->command_pool_);
        result != VK_SUCCESS) {
        return VulkanFail("vkCreateCommandPool", result);
    }
    return out;
}

PresentScaler::~PresentScaler() {
    const VkDevice device = device_.device();
    // A present may still wait on a slot's semaphore, which no fence covers. The caller holds the queue.
    if (!slots_.empty()) vkQueueWaitIdle(device_.queue());
    for (Slot& slot : slots_) {
        if (slot.fence != VK_NULL_HANDLE) {
            vkWaitForFences(device, 1, &slot.fence, VK_TRUE, kFenceTimeoutNs);
            vkDestroyFence(device, slot.fence, nullptr);
        }
        if (slot.done != VK_NULL_HANDLE) vkDestroySemaphore(device, slot.done, nullptr);
        DestroyImage(slot);
    }
    if (command_pool_ != VK_NULL_HANDLE) vkDestroyCommandPool(device, command_pool_, nullptr);
}

void PresentScaler::DestroyImage(Slot& slot) {
    if (slot.view != VK_NULL_HANDLE) vkDestroyImageView(device_.device(), slot.view, nullptr);
    if (slot.image != VK_NULL_HANDLE) vmaDestroyImage(device_.allocator(), slot.image, slot.memory);
    slot.view = VK_NULL_HANDLE;
    slot.image = VK_NULL_HANDLE;
    slot.memory = nullptr;
    slot.extent = {};
}

Result<PresentScaler::Slot*> PresentScaler::EnsureSlot(std::uint32_t index) {
    if (index >= slots_.size()) slots_.resize(index + 1);
    Slot& slot = slots_[index];
    if (slot.commands != VK_NULL_HANDLE) return &slot;
    const VkDevice device = device_.device();
    VkCommandBufferAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate.commandPool = command_pool_;
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate.commandBufferCount = 1;
    if (const VkResult result = vkAllocateCommandBuffers(device, &allocate, &slot.commands); result != VK_SUCCESS) {
        return VulkanFail("vkAllocateCommandBuffers", result);
    }
    VkFenceCreateInfo fence{};
    fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    if (const VkResult result = vkCreateFence(device, &fence, nullptr, &slot.fence); result != VK_SUCCESS) {
        return VulkanFail("vkCreateFence", result);
    }
    VkSemaphoreCreateInfo semaphore{};
    semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    if (const VkResult result = vkCreateSemaphore(device, &semaphore, nullptr, &slot.done); result != VK_SUCCESS) {
        return VulkanFail("vkCreateSemaphore", result);
    }
    return &slot;
}

Result<PresentScaler::Target> PresentScaler::TargetFor(const VulkanSwapchain::Frame& frame, VkExtent2D size) {
    // A rebuilt swapchain may have another format.
    if (frame.format != format_) {
        NIGHTCAP_TRY(filter, BlitFilter(device_.physical_device(), frame.format));
        format_ = frame.format;
        filter_ = filter;
    }
    NIGHTCAP_TRY(slot, EnsureSlot(frame.index));
    if (slot->image != VK_NULL_HANDLE && slot->extent.width == size.width && slot->extent.height == size.height &&
        slot->format == frame.format) {
        return Target{slot->image, slot->view, slot->extent};
    }
    if (slot->fence == VK_NULL_HANDLE) return fail("the frame's fence is gone");
    // The last scale of this slot may still be reading the old image.
    if (const VkResult result = vkWaitForFences(device_.device(), 1, &slot->fence, VK_TRUE, kFenceTimeoutNs);
        result != VK_SUCCESS) {
        return VulkanFail("vkWaitForFences", result);
    }
    DestroyImage(*slot);
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = frame.format;
    info.extent = {size.width, size.height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage =
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO;
    if (const VkResult result =
            vmaCreateImage(device_.allocator(), &info, &allocation, &slot->image, &slot->memory, nullptr);
        result != VK_SUCCESS) {
        return VulkanFail("vmaCreateImage", result);
    }
    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = slot->image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = frame.format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (const VkResult result = vkCreateImageView(device_.device(), &view, nullptr, &slot->view);
        result != VK_SUCCESS) {
        DestroyImage(*slot);
        return VulkanFail("vkCreateImageView", result);
    }
    slot->extent = size;
    slot->format = frame.format;
    return Target{slot->image, slot->view, slot->extent};
}

Result<VkSemaphore> PresentScaler::Scale(const VulkanSwapchain::Frame& frame, std::span<const VkCommandBuffer> after) {
    if (frame.index >= slots_.size() || slots_[frame.index].image == VK_NULL_HANDLE) {
        return fail("no image was drawn for this frame");
    }
    Slot& slot = slots_[frame.index];
    if (slot.fence == VK_NULL_HANDLE) return fail("the frame's fence is gone");
    const VkDevice device = device_.device();
    if (const VkResult result = vkWaitForFences(device, 1, &slot.fence, VK_TRUE, kFenceTimeoutNs);
        result != VK_SUCCESS) {
        return VulkanFail("vkWaitForFences", result);
    }
    VkCommandBuffer commands = slot.commands;
    vkResetCommandBuffer(commands, 0);
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(commands, &begin);
    Barrier(commands, slot.image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    Barrier(commands, frame.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_2_NONE,
            VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkImageBlit region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.srcOffsets[1] = {
        static_cast<std::int32_t>(slot.extent.width), static_cast<std::int32_t>(slot.extent.height), 1};
    region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.dstOffsets[1] = {
        static_cast<std::int32_t>(frame.extent.width), static_cast<std::int32_t>(frame.extent.height), 1};
    vkCmdBlitImage(commands, slot.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, frame.image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, filter_);
    if (after.empty()) {
        Barrier(commands, frame.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE);
    } else {
        Barrier(commands, frame.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    }
    if (const VkResult result = vkEndCommandBuffer(commands); result != VK_SUCCESS) {
        return VulkanFail("vkEndCommandBuffer", result);
    }

    VkSemaphoreSubmitInfo wait{};
    wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    wait.semaphore = frame.rendered;
    wait.stageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
    VkSemaphoreSubmitInfo signal{};
    signal.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signal.semaphore = slot.done;
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    std::vector<VkCommandBufferSubmitInfo> buffers(1 + after.size());
    for (VkCommandBufferSubmitInfo& buffer : buffers) buffer.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    buffers[0].commandBuffer = commands;
    for (std::size_t i = 0; i < after.size(); ++i) buffers[i + 1].commandBuffer = after[i];
    VkSubmitInfo2 submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit.waitSemaphoreInfoCount = 1;
    submit.pWaitSemaphoreInfos = &wait;
    submit.commandBufferInfoCount = static_cast<std::uint32_t>(buffers.size());
    submit.pCommandBufferInfos = buffers.data();
    submit.signalSemaphoreInfoCount = 1;
    submit.pSignalSemaphoreInfos = &signal;
    vkResetFences(device, 1, &slot.fence);
    if (const VkResult result = vkQueueSubmit2(device_.queue(), 1, &submit, slot.fence); result != VK_SUCCESS) {
        // The fence was reset; signal it again so the next wait does not stall.
        slot.fence_lives.reset();
        vkDestroyFence(device, slot.fence, nullptr);
        VkFenceCreateInfo signaled{};
        signaled.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        signaled.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (vkCreateFence(device, &signaled, nullptr, &slot.fence) != VK_SUCCESS) slot.fence = VK_NULL_HANDLE;
        return VulkanFail("vkQueueSubmit2", result);
    }
    if (slot.fence_lives == nullptr) slot.fence_lives = std::make_shared<char>();
    slot.use = {VK_NULL_HANDLE, 0, slot.fence, slot.fence_lives};
    return slot.done;
}

}  // namespace nightcap::graphics
