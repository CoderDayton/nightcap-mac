// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_GRAPHICS_OVERLAY_COMPOSITOR_H_
#define NIGHTCAP_GRAPHICS_OVERLAY_COMPOSITOR_H_

#include <vulkan/vulkan.h>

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
  static std::shared_ptr<OverlaySource> Showing(SDL_Window* window, VkExtent2D extent);
  ~OverlayCompositor();

  OverlayCompositor(const OverlayCompositor&) = delete;
  OverlayCompositor& operator=(const OverlayCompositor&) = delete;

  Result<VkSemaphore> Draw(const VulkanSwapchain::Frame& frame, OverlaySource& source);

 private:
  struct Slot {
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore done = VK_NULL_HANDLE;
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation_T* staging_memory = nullptr;
    void* mapped = nullptr;
    VkDeviceSize staging_size = 0;
  };

  explicit OverlayCompositor(const VulkanDevice& device) : device_(device) {}

  Result<void> Init();
  Result<void> EnsurePipeline(VkFormat format);
  Result<void> EnsureTexture(VkFormat format);
  Result<Slot*> EnsureSlot(std::uint32_t index);
  Result<void> EnsureStaging(Slot& slot, VkDeviceSize size);
  void DestroyTexture();

  const VulkanDevice& device_;
  VkShaderModule vertex_ = VK_NULL_HANDLE;
  VkShaderModule fragment_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout layout_ = VK_NULL_HANDLE;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
  VkFormat pipeline_format_ = VK_FORMAT_UNDEFINED;
  VkSampler sampler_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  VkDescriptorSet set_ = VK_NULL_HANDLE;
  VkCommandPool command_pool_ = VK_NULL_HANDLE;
  VkImage texture_ = VK_NULL_HANDLE;
  VmaAllocation_T* texture_memory_ = nullptr;
  VkImageView texture_view_ = VK_NULL_HANDLE;
  VkFormat texture_format_ = VK_FORMAT_UNDEFINED;
  std::uint32_t texture_width_ = 0;
  std::uint32_t texture_height_ = 0;
  std::vector<Slot> slots_;
  OverlayImage image_;
  std::uint64_t uploaded_ = 0;
};

}

#endif
