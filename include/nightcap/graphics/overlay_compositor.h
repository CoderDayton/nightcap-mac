// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_OVERLAY_COMPOSITOR_H_
#define NIGHTCAP_GRAPHICS_OVERLAY_COMPOSITOR_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/graphics/overlay_source.h"
#include "nightcap/graphics/vulkan_device.h"
#include "nightcap/graphics/vulkan_swapchain.h"

struct SDL_Window;
struct VmaAllocation_T;

namespace nightcap::graphics {

class OverlayCompositor final {
public:
    static Result<std::unique_ptr<OverlayCompositor>> Create(const VulkanDevice& device);
    static std::shared_ptr<const OverlayFrame> Showing(SDL_Window* window, VkExtent2D extent);
    ~OverlayCompositor();

    OverlayCompositor(const OverlayCompositor&) = delete;
    OverlayCompositor& operator=(const OverlayCompositor&) = delete;

    Result<VkSemaphore> Draw(const VulkanSwapchain::Frame& frame, const OverlayFrame& overlay);

private:
    struct Texture {
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation_T* memory = nullptr;
        VkImageView view = VK_NULL_HANDLE;
        VkDescriptorSet set = VK_NULL_HANDLE;
        LayerTexture state;
    };

    struct Slot {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        VkSemaphore done = VK_NULL_HANDLE;
        VkBuffer staging = VK_NULL_HANDLE;
        VmaAllocation_T* staging_memory = nullptr;
        void* mapped = nullptr;
        VkDeviceSize staging_size = 0;
        VkDescriptorPool pool = VK_NULL_HANDLE;
        std::array<Texture, kMaxOverlayLayers> textures{};
    };

    struct Pipeline {
        VkFormat format = VK_FORMAT_UNDEFINED;
        VkPipeline pipeline = VK_NULL_HANDLE;
    };

    struct Report {
        bool enabled = false;
        std::uint64_t interval_ns = 0;
        std::uint64_t started_ns = 0;
        std::uint64_t frames = 0;
        std::uint64_t drawn = 0;
        std::uint64_t uploads = 0;
        std::uint64_t bytes = 0;
        std::uint64_t cpu_ns = 0;
    };

    explicit OverlayCompositor(const VulkanDevice& device) : device_(device) {}

    Result<void> Init();
    Result<VkPipeline> PipelineFor(VkFormat format);
    Result<Slot*> EnsureSlot(std::uint32_t index);
    Result<void> EnsureStaging(Slot& slot, VkDeviceSize size);
    Result<void> RecreateTexture(Texture& texture, LayerExtent extent, VkFormat format);
    void DestroyTexture(Texture& texture);
    Result<VkSemaphore> Record(const VulkanSwapchain::Frame& frame, const OverlayFrame& overlay);
    void NoteCost(std::uint64_t started_ns, std::uint64_t uploads, std::uint64_t bytes, bool drew);

    const VulkanDevice& device_;
    VkShaderModule vertex_ = VK_NULL_HANDLE;
    VkShaderModule fragment_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkCommandPool command_pool_ = VK_NULL_HANDLE;
    std::vector<Pipeline> pipelines_;
    std::vector<Slot> slots_;
    Report report_;
};

}

#endif
