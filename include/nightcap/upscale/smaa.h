// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_SMAA_H_
#define NIGHTCAP_UPSCALE_SMAA_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/graphics/vulkan_device.h"
#include "nightcap/upscale/sharpen.h"

struct VmaAllocation_T;

namespace nightcap::upscale {

// SMAA 1x over a whole gamma-space picture: edges and blend weights in compute
// (Record), then the blend as a draw (Draw). It needs no depth, camera or
// history.
class Smaa {
public:
    static Result<std::unique_ptr<Smaa>> Create(const graphics::VulkanDevice& device);
    ~Smaa();
    Smaa(const Smaa&) = delete;
    Smaa& operator=(const Smaa&) = delete;

    // Outside rendering. `picture`, `size` large, must be in `layout` and
    // readable by compute and fragment shaders until Draw has run.
    Result<void> Record(VkCommandBuffer commands, VkImageView picture, VkImageLayout layout, VkExtent2D size);
    // Inside rendering: the recorded picture, anti-aliased, over `size` pixels
    // of `target` (its sharpness is not applied). The caller re-sends its own
    // state after.
    Result<void> Draw(VkCommandBuffer commands, const DrawTarget& target);

    std::uint64_t bytes() const { return bytes_; }

private:
    struct Image {
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VmaAllocation_T* memory = nullptr;
    };
    struct Pipeline {
        DrawTarget target;
        VkPipeline pipeline = VK_NULL_HANDLE;
    };
    struct Retired {
        std::vector<Image> images;
        std::uint64_t frame = 0;
    };
    // More than the frames the queue can have in flight.
    static constexpr std::size_t kSlots = 8;

    explicit Smaa(const graphics::VulkanDevice& device) : device_(device) {}
    Result<void> Init();
    Result<Image> MakeImage(VkExtent2D size, VkFormat format, VkImageUsageFlags usage);
    void Destroy(Image& image);
    Result<void> LoadTables(VkCommandBuffer commands);
    Result<void> Resize(VkCommandBuffer commands, VkExtent2D size);
    Result<VkPipeline> ResolveFor(const DrawTarget& target);

    const graphics::VulkanDevice& device_;
    VkSampler linear_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline edges_pipeline_ = VK_NULL_HANDLE;
    VkPipeline weights_pipeline_ = VK_NULL_HANDLE;
    VkShaderModule vertex_ = VK_NULL_HANDLE;
    VkShaderModule fragment_ = VK_NULL_HANDLE;
    std::vector<Pipeline> resolves_;
    std::array<VkDescriptorPool, kSlots> pools_{};
    VkBuffer params_ = VK_NULL_HANDLE;
    VmaAllocation_T* params_memory_ = nullptr;
    VkBuffer staging_ = VK_NULL_HANDLE;
    VmaAllocation_T* staging_memory_ = nullptr;
    bool tables_loaded_ = false;
    Image area_;
    Image search_;
    Image edges_;
    Image weights_;
    Image mask_;
    std::vector<Retired> retired_;
    VkExtent2D size_{};
    VkDescriptorSet set_ = VK_NULL_HANDLE;
    std::uint64_t frame_ = 0;
    std::uint64_t bytes_ = 0;
    std::uint64_t table_bytes_ = 0;
};

}  // namespace nightcap::upscale

#endif
