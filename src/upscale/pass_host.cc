// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/pass_host.h"

#include <vk_mem_alloc.h>

#include <utility>

#include "vulkan_parts.h"

namespace nightcap::upscale {

using graphics::VulkanFail;

Result<void> PassHost::InitHost(std::span<const VkDescriptorPoolSize> pool_sizes, std::uint32_t sets,
                                VkDeviceSize slot_bytes, HostMemory memory) {
    const VkDevice device = device_.device();
    NIGHTCAP_TRY(linear, parts::Sampler(device, VK_FILTER_LINEAR));
    linear_ = linear;
    NIGHTCAP_TRY(nearest, parts::Sampler(device, VK_FILTER_NEAREST));
    nearest_ = nearest;

    params_kind_ = memory;
    NIGHTCAP_TRY_VOID(ResizeSlots(slot_bytes));

    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = sets;
    pool.poolSizeCount = static_cast<std::uint32_t>(pool_sizes.size());
    pool.pPoolSizes = pool_sizes.data();
    pools_.resize(kSlots);
    for (VkDescriptorPool& made : pools_) {
        if (const VkResult result = vkCreateDescriptorPool(device, &pool, nullptr, &made); result != VK_SUCCESS) {
            return VulkanFail("vkCreateDescriptorPool", result);
        }
    }
    return {};
}

Result<void> PassHost::ResizeSlots(VkDeviceSize slot_bytes) {
    VkBufferCreateInfo buffer{};
    buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer.size = kSlots * slot_bytes;
    buffer.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VmaAllocationCreateInfo host{};
    host.usage = VMA_MEMORY_USAGE_AUTO;
    host.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT |
                 (params_kind_ == HostMemory::kReadBack ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                                                        : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    host.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VkBuffer made = VK_NULL_HANDLE;
    VmaAllocation_T* memory = nullptr;
    VmaAllocationInfo mapped{};
    if (const VkResult result = vmaCreateBuffer(device_.allocator(), &buffer, &host, &made, &memory, &mapped);
        result != VK_SUCCESS) {
        return VulkanFail("vmaCreateBuffer", result);
    }
    if (params_ != VK_NULL_HANDLE) retired_.push_back({{}, frame_, params_, params_memory_});
    params_ = made;
    params_memory_ = memory;
    params_mapped_ = mapped.pMappedData;
    slot_bytes_ = slot_bytes;
    return {};
}

PassHost::~PassHost() {
    const VkDevice device = device_.device();
    FreeRetired(true);
    for (const VkDescriptorPool pool : pools_) {
        if (pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(device, pool, nullptr);
    }
    if (params_ != VK_NULL_HANDLE) vmaDestroyBuffer(device_.allocator(), params_, params_memory_);
    for (const VkSampler sampler : {linear_, nearest_}) {
        if (sampler != VK_NULL_HANDLE) vkDestroySampler(device, sampler, nullptr);
    }
}

void PassHost::WaitIdle() {
    const std::lock_guard guard(queue_lock_);
    vkQueueWaitIdle(device_.queue());
}

Result<PassHost::Image> PassHost::MakeImage(VkExtent2D size, VkFormat format, VkImageUsageFlags usage,
                                            std::uint32_t levels) {
    Image out;
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {size.width, size.height, 1};
    info.mipLevels = levels;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VmaAllocationInfo made{};
    if (const VkResult result = vmaCreateImage(device_.allocator(), &info, &allocation, &out.image, &out.memory, &made);
        result != VK_SUCCESS) {
        return VulkanFail("vmaCreateImage", result);
    }
    bytes_ += made.size;
    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = out.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
    if (const VkResult result = vkCreateImageView(device_.device(), &view, nullptr, &out.view); result != VK_SUCCESS) {
        Destroy(out);
        return VulkanFail("vkCreateImageView", result);
    }
    for (std::uint32_t level = 0; levels > 1 && level < levels; ++level) {
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, 1, 0, 1};
        VkImageView one = VK_NULL_HANDLE;
        if (const VkResult result = vkCreateImageView(device_.device(), &view, nullptr, &one); result != VK_SUCCESS) {
            Destroy(out);
            return VulkanFail("vkCreateImageView", result);
        }
        out.levels.push_back(one);
    }
    return out;
}

void PassHost::Destroy(Image& image) {
    for (const VkImageView level : image.levels) vkDestroyImageView(device_.device(), level, nullptr);
    if (image.view != VK_NULL_HANDLE) vkDestroyImageView(device_.device(), image.view, nullptr);
    if (image.image != VK_NULL_HANDLE) vmaDestroyImage(device_.allocator(), image.image, image.memory);
    image = {};
}

Result<VkDescriptorSet> PassHost::Allocate(VkDescriptorPool pool, VkDescriptorSetLayout layout) {
    VkDescriptorSetAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = pool;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (const VkResult result = vkAllocateDescriptorSets(device_.device(), &allocate, &set); result != VK_SUCCESS) {
        return VulkanFail("vkAllocateDescriptorSets", result);
    }
    return set;
}

PassHost::Slot PassHost::NextSlot() {
    Slot slot;
    slot.index = frame_++ % kSlots;
    slot.pool = pools_[slot.index];
    slot.offset = slot.index * slot_bytes_;
    slot.mapped = static_cast<char*>(params_mapped_) + slot.offset;
    vkResetDescriptorPool(device_.device(), slot.pool, 0);
    return slot;
}

void PassHost::Retire(std::vector<Image> images) {
    if (!images.empty()) retired_.push_back({std::move(images), frame_, VK_NULL_HANDLE, nullptr});
}

void PassHost::FreeRetired(bool all) {
    std::erase_if(retired_, [&](Retired& retired) {
        if (!all && frame_ < retired.frame + kSlots) return false;
        for (Image& image : retired.images) Destroy(image);
        if (retired.buffer != VK_NULL_HANDLE) vmaDestroyBuffer(device_.allocator(), retired.buffer, retired.memory);
        return true;
    });
}

}  // namespace nightcap::upscale
