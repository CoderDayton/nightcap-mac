// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_OVERLAY_COMPOSITOR_H_
#define NIGHTCAP_GRAPHICS_OVERLAY_COMPOSITOR_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/graphics/gpu_use.h"
#include "nightcap/graphics/overlay_source.h"
#include "nightcap/graphics/vulkan_device.h"
#include "nightcap/graphics/vulkan_swapchain.h"

struct SDL_Window;
struct VmaAllocation_T;

namespace nightcap::graphics {

// Draws the overlay from inside the submission that finishes the frame: one of its own cost a frame about 5 us of CPU
// time and 9 us of GPU time. What it records is used again until a picture or its place changes.
class OverlayCompositor final {
public:
    static Result<std::unique_ptr<OverlayCompositor>> Create(const VulkanDevice& device);
    static std::shared_ptr<const OverlayFrame> Showing(SDL_Window* window, VkExtent2D extent);
    ~OverlayCompositor();

    OverlayCompositor(const OverlayCompositor&) = delete;
    OverlayCompositor& operator=(const OverlayCompositor&) = delete;

    // Submit these last, in this order, and then call Submitted. They take the frame's image in
    // COLOR_ATTACHMENT_OPTIMAL and leave it in PRESENT_SRC. None when there is nothing to draw.
    Result<std::span<const VkCommandBuffer>> Prepare(const VulkanSwapchain::Frame& frame,
                                                     std::shared_ptr<const OverlayFrame> overlay);
    // Without a use, the submission failed.
    void Submitted(std::uint32_t index, std::optional<GpuUse> use);

private:
    struct Texture {
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation_T* memory = nullptr;
        VkImageView view = VK_NULL_HANDLE;
        VkDescriptorSet set = VK_NULL_HANDLE;
        LayerTexture state;
        std::uint64_t uploading = 0;
    };

    struct Recorded {
        VkImage image = VK_NULL_HANDLE;
        std::uint64_t generation = 0;
        VkFormat format = VK_FORMAT_UNDEFINED;
        LayerExtent view;
        LayerClip area;
        std::uint32_t layers = 0;
        friend bool operator==(const Recorded&, const Recorded&) = default;
    };

    struct Slot {
        std::array<VkCommandBuffer, 2> commands{};
        GpuUse use;
        std::shared_ptr<const OverlayFrame> shown;  // what `commands` draw, null when they must be made again
        std::optional<Recorded> recorded;
        VkBuffer placed = VK_NULL_HANDLE;
        VmaAllocation_T* placed_memory = nullptr;
        void* placed_at = nullptr;
        std::size_t pieces_per_layer = 0;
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
    Result<void> EnsurePlaced(Slot& slot, std::size_t pieces);
    Result<void> RecreateTexture(Texture& texture, LayerExtent extent, VkFormat format);
    void DestroyTexture(Texture& texture);
    Result<std::span<const VkCommandBuffer>> Update(const VulkanSwapchain::Frame& frame,
                                                    std::shared_ptr<const OverlayFrame> overlay);
    Result<void> RecordDraws(Slot& slot, const VulkanSwapchain::Frame& frame);
    void NoteCost(std::uint64_t started_ns, bool drew);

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
