// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_UPSCALER_H_
#define NIGHTCAP_UPSCALE_UPSCALER_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/graphics/vulkan_device.h"
#include "nightcap/upscale/camera.h"
#include "nightcap/upscale/kind.h"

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
  // Called before each GPU step with its name and with null after the last,
  // so a trace can time the steps apart; empty when nothing is timed.
  std::function<void(const char* step)> step;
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

// What SGSR 2 and FSR 3.1 share: the depth resolve, the SA-RCAS draw of the
// result, per-frame descriptor pools and parameters, and image lifetimes.
class Upscaler {
 public:
  static Result<std::unique_ptr<Upscaler>> Create(UpscalerKind kind, const graphics::VulkanDevice& device,
                                                  std::mutex& queue_lock);
  virtual ~Upscaler();
  Upscaler(const Upscaler&) = delete;
  Upscaler& operator=(const Upscaler&) = delete;

  virtual const char* name() const = 0;
  // Outside rendering. The inputs must be in the layouts named.
  Result<void> Record(VkCommandBuffer commands, const SceneInputs& inputs);
  // Inside rendering: the last recorded result over `viewport`, as a Metal
  // viewport (top-left origin). The caller re-sends its own state after.
  Result<void> Draw(VkCommandBuffer commands, const DrawTarget& target, const VkViewport& viewport,
                    const VkRect2D& scissor);
  std::uint64_t bytes() const { return bytes_; }

 protected:
  struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation_T* memory = nullptr;
    std::vector<VkImageView> levels;
  };
  struct Frame {
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    void* mapped = nullptr;
    std::size_t slot = 0;
    VkImageView depth = VK_NULL_HANDLE;
    VkImageView previous_depth = VK_NULL_HANDLE;
    bool reset = true;
  };

  // More than the frames the queue can have in flight, so a slot's
  // descriptors and parameters are never rewritten while the GPU reads them.
  static constexpr std::size_t kSlots = 8;
  static constexpr VkDeviceSize kSlotBytes = 1024;
  static constexpr VkImageUsageFlags kReadWrite = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

  Upscaler(const graphics::VulkanDevice& device, std::mutex& queue_lock) : device_(device), queue_lock_(queue_lock) {}
  Result<void> Init(std::span<const VkDescriptorPoolSize> pool, std::uint32_t sets);
  Result<Image> MakeImage(VkExtent2D size, VkFormat format, VkImageUsageFlags usage, std::uint32_t levels = 1);
  Result<VkDescriptorSet> Allocate(VkDescriptorPool pool, VkDescriptorSetLayout layout);
  // For a subclass's destructor: the GPU is done with every image after it.
  void WaitIdle();
  void Destroy(Image& image);
  VkBuffer params() const { return params_; }
  VkSampler linear() const { return linear_; }
  VkSampler nearest() const { return nearest_; }
  const Image& output() const { return output_; }
  std::uint64_t frame() const { return frame_; }
  const graphics::VulkanDevice& device_;

 private:
  struct Blit {
    DrawTarget target;
    VkPipeline pipeline = VK_NULL_HANDLE;
  };
  struct Retired {
    std::vector<Image> images;
    std::uint64_t frame = 0;
  };

  // The subclass's own images, made on a resize after the shared ones; all
  // are in GENERAL by Prepare, which may clear them.
  virtual Result<void> MakeImages(VkExtent2D render, VkExtent2D display) = 0;
  virtual void Prepare(VkCommandBuffer commands) = 0;
  virtual std::vector<Image*> Images() = 0;
  virtual Result<void> RecordPasses(VkCommandBuffer commands, const SceneInputs& inputs, const Frame& frame) = 0;

  Result<void> Resize(VkCommandBuffer commands, VkExtent2D render, VkExtent2D display);
  std::vector<Image*> AllImages();
  // Images a resize replaced, freed once kSlots later frames were recorded.
  void FreeRetired(bool all);
  Result<VkPipeline> BlitFor(const DrawTarget& target);

  std::mutex& queue_lock_;
  VkSampler linear_ = VK_NULL_HANDLE;
  VkSampler nearest_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout depth_layout_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout blit_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout depth_pipeline_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout blit_pipeline_layout_ = VK_NULL_HANDLE;
  VkPipeline depth_single_ = VK_NULL_HANDLE;
  VkPipeline depth_multisampled_ = VK_NULL_HANDLE;
  VkShaderModule sa_rcas_vertex_ = VK_NULL_HANDLE;
  VkShaderModule sa_rcas_fragment_ = VK_NULL_HANDLE;
  std::vector<Blit> blits_;
  VkBuffer params_ = VK_NULL_HANDLE;
  VmaAllocation_T* params_memory_ = nullptr;
  void* params_mapped_ = nullptr;
  std::vector<VkDescriptorPool> pools_;
  std::uint64_t frame_ = 0;
  // The last Record's output, from its slot's pool: a buffer recorded before
  // a resize keeps the set and images it bound.
  VkDescriptorSet shown_set_ = VK_NULL_HANDLE;
  std::vector<Retired> retired_;
  VkExtent2D render_{};
  VkExtent2D display_{};
  std::array<Image, 2> depth_;
  std::uint32_t depth_at_ = 0;
  Image output_;
  bool valid_ = false;
  std::uint64_t bytes_ = 0;
};

}  // namespace nightcap::upscale

#endif
