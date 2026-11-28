// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_SGSR2_H_
#define NIGHTCAP_UPSCALE_SGSR2_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/graphics/vulkan_device.h"
#include "nightcap/upscale/camera.h"

struct VmaAllocation_T;

namespace nightcap::upscale {

// The client's 3D scene, drawn into the top-left `render` corner of its
// images, and the size it is shown at.
struct SceneInputs {
  VkImageView color = VK_NULL_HANDLE;
  VkImageLayout color_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  // Reverse-Z, one aspect only.
  VkImageView depth = VK_NULL_HANDLE;
  VkImageLayout depth_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  std::uint32_t depth_samples = 1;
  // The scene as it was before its first see-through draw, the size of
  // `render` or larger, for the reactive mask; none leaves the mask empty.
  VkImageView opaque = VK_NULL_HANDLE;
  VkImageLayout opaque_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  VkExtent2D render{};
  VkExtent2D display{};
  Reprojection camera;
};

struct DrawTarget {
  std::array<VkFormat, 8> colors{};
  std::uint32_t color_count = 0;
  VkFormat depth = VK_FORMAT_UNDEFINED;
  VkFormat stencil = VK_FORMAT_UNDEFINED;
  VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
  // SA-RCAS strength, 0 to 1; 0 draws the result as it is.
  float sharpness = 0.0F;

  friend bool operator==(const DrawTarget&, const DrawTarget&) = default;
};

class Sgsr2 final {
 public:
  // `queue_lock` guards the device's queue; a resize waits for it to idle.
  static Result<std::unique_ptr<Sgsr2>> Create(const graphics::VulkanDevice& device, std::mutex& queue_lock);
  ~Sgsr2();
  Sgsr2(const Sgsr2&) = delete;
  Sgsr2& operator=(const Sgsr2&) = delete;

  // Outside rendering. The inputs must be in the layouts named.
  Result<void> Record(VkCommandBuffer commands, const SceneInputs& inputs);
  // Inside rendering: the last recorded result over `viewport`, as a Metal
  // viewport (top-left origin). The caller re-sends its own state after.
  Result<void> Draw(VkCommandBuffer commands, const DrawTarget& target, const VkViewport& viewport,
                    const VkRect2D& scissor);
  std::uint64_t bytes() const { return bytes_; }

 private:
  struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation_T* memory = nullptr;
  };
  struct Slot {
    VkDescriptorPool pool = VK_NULL_HANDLE;
  };
  struct Blit {
    DrawTarget target;
    VkPipeline pipeline = VK_NULL_HANDLE;
  };

  Sgsr2(const graphics::VulkanDevice& device, std::mutex& queue_lock) : device_(device), queue_lock_(queue_lock) {}
  Result<void> Init();
  Result<void> Resize(VkCommandBuffer commands, VkExtent2D render, VkExtent2D display);
  Result<Image> MakeImage(VkExtent2D size, VkFormat format, VkImageUsageFlags usage);
  void Destroy(Image& image);
  void DestroyImages();
  // Images a resize replaced, freed once kSlots later frames were recorded.
  void FreeRetired(bool all);
  Result<VkPipeline> BlitFor(const DrawTarget& target);
  void Measure(std::size_t slot);

  const graphics::VulkanDevice& device_;
  std::mutex& queue_lock_;
  VkSampler linear_ = VK_NULL_HANDLE;
  VkSampler nearest_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout depth_layout_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout pass_layout_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout blit_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout depth_pipeline_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout pass_pipeline_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout blit_pipeline_layout_ = VK_NULL_HANDLE;
  VkPipeline depth_single_ = VK_NULL_HANDLE;
  VkPipeline depth_multisampled_ = VK_NULL_HANDLE;
  VkPipeline convert_ = VK_NULL_HANDLE;
  VkPipeline upscale_ = VK_NULL_HANDLE;
  VkShaderModule sa_rcas_vertex_ = VK_NULL_HANDLE;
  VkShaderModule sa_rcas_fragment_ = VK_NULL_HANDLE;
  std::vector<Blit> blits_;
  VkBuffer params_ = VK_NULL_HANDLE;
  VmaAllocation_T* params_memory_ = nullptr;
  void* params_mapped_ = nullptr;
  // NIGHTCAP_SGSR2_MEASURE: SGSR 2's history error sums, one slot a frame.
  VkBuffer measured_ = VK_NULL_HANDLE;
  VmaAllocation_T* measured_memory_ = nullptr;
  void* measured_mapped_ = nullptr;
  std::array<std::uint64_t, 11> measured_sums_{};
  std::vector<Slot> slots_;
  std::uint64_t frame_ = 0;
  // The last Record's output, from its slot's pool: a buffer recorded before
  // a resize keeps the set and images it bound.
  VkDescriptorSet shown_set_ = VK_NULL_HANDLE;
  struct Retired {
    std::vector<Image> images;
    std::uint64_t frame = 0;
  };
  std::vector<Retired> retired_;

  VkExtent2D render_{};
  VkExtent2D display_{};
  // This frame's depth and luma at frame_at_ and the last one's beside them,
  // for the previous-depth check and the camera-held motion's patch match.
  std::array<Image, 2> depth_;
  std::uint32_t frame_at_ = 0;
  std::array<float, 2> previous_jitter_{};
  Image velocity_;
  Image motion_;
  std::array<Image, 2> luma_;
  Image reactive_;
  std::array<Image, 2> history_;
  Image output_;
  std::uint32_t history_at_ = 0;
  bool history_valid_ = false;
  std::uint64_t bytes_ = 0;
};

}

#endif
