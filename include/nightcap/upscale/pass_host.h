// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_PASS_HOST_H_
#define NIGHTCAP_UPSCALE_PASS_HOST_H_

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/graphics/vulkan_device.h"

struct VmaAllocation_T;

namespace nightcap::upscale {

// Shared by the upscalers.
class PassHost {
public:
    virtual ~PassHost();
    PassHost(const PassHost&) = delete;
    PassHost& operator=(const PassHost&) = delete;

    std::uint64_t bytes() const { return bytes_; }

protected:
    struct Image {
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VmaAllocation_T* memory = nullptr;
        std::vector<VkImageView> levels;
    };
    struct Slot {
        VkDescriptorPool pool = VK_NULL_HANDLE;
        VkDeviceSize offset = 0;
        void* mapped = nullptr;
        std::size_t index = 0;
    };

    // More than the frames the queue can have in flight, so a slot's
    // descriptors and parameters are never rewritten while the GPU reads them.
    static constexpr std::size_t kSlots = 8;
    static constexpr VkImageUsageFlags kReadWrite = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    // What the CPU reads back must be cached, or each read crosses the bus.
    enum class HostMemory { kWriteOnly, kReadBack };

    PassHost(const graphics::VulkanDevice& device, std::mutex& queue_lock) : device_(device), queue_lock_(queue_lock) {}
    Result<void> InitHost(std::span<const VkDescriptorPoolSize> pool, std::uint32_t sets, VkDeviceSize slot_bytes,
                          HostMemory memory = HostMemory::kWriteOnly);
    Result<Image> MakeImage(VkExtent2D size, VkFormat format, VkImageUsageFlags usage, std::uint32_t levels = 1);
    void Destroy(Image& image);
    Result<VkDescriptorSet> Allocate(VkDescriptorPool pool, VkDescriptorSetLayout layout);
    void WaitIdle();
    Slot NextSlot();
    // Slots of this size from the next one on. What was in the old ones is gone.
    Result<void> ResizeSlots(VkDeviceSize slot_bytes);
    // Buffers recorded earlier may still read these: freed kSlots frames on.
    void Retire(std::vector<Image> images);
    void FreeRetired(bool all);
    void ForgetBytes() { bytes_ = 0; }

    VkBuffer params() const { return params_; }
    VkDeviceSize slot_bytes() const { return slot_bytes_; }
    VkSampler linear() const { return linear_; }
    VkSampler nearest() const { return nearest_; }
    std::uint64_t frame() const { return frame_; }
    const graphics::VulkanDevice& device_;

private:
    struct Retired {
        std::vector<Image> images;
        std::uint64_t frame = 0;
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation_T* memory = nullptr;
    };

    std::mutex& queue_lock_;
    VkSampler linear_ = VK_NULL_HANDLE;
    VkSampler nearest_ = VK_NULL_HANDLE;
    VkBuffer params_ = VK_NULL_HANDLE;
    VmaAllocation_T* params_memory_ = nullptr;
    void* params_mapped_ = nullptr;
    HostMemory params_kind_ = HostMemory::kWriteOnly;
    VkDeviceSize slot_bytes_ = 0;
    std::vector<VkDescriptorPool> pools_;
    std::uint64_t frame_ = 0;
    std::vector<Retired> retired_;
    std::uint64_t bytes_ = 0;
};

}  // namespace nightcap::upscale

#endif
