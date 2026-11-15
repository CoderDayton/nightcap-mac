// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_SRC_METAL_BINDINGS_H_
#define NIGHTCAP_SRC_METAL_BINDINGS_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/metal/pipeline.h"
#include "nightcap/metal/resources.h"

namespace nightcap::metal {

struct StageBindings {
  struct BufferBinding {
    std::shared_ptr<Buffer> buffer;
    std::uint64_t offset = 0;
  };
  std::array<BufferBinding, kBufferSlots> buffers;
  std::array<std::shared_ptr<Texture>, kTextureSlots> textures;
  std::array<std::shared_ptr<Sampler>, kSamplerSlots> samplers;
};
// Indexed by air::Stage.
using Bindings = std::array<StageBindings, 3>;

class DescriptorArena {
 public:
  Result<VkDescriptorSet> Allocate(VkDevice device, VkDescriptorSetLayout layout);
  VkDescriptorSet Find(std::span<const std::uint64_t> contents) const;
  void Remember(std::span<const std::uint64_t> contents, VkDescriptorSet set);
  void Reset(VkDevice device);
  void Destroy(VkDevice device);

 private:
  struct Written {
    std::uint32_t at = 0;
    std::uint32_t size = 0;
    VkDescriptorSet set = VK_NULL_HANDLE;
  };
  std::vector<VkDescriptorPool> pools_;
  std::size_t current_ = 0;
  std::vector<std::uint64_t> contents_;
  std::unordered_multimap<std::uint64_t, Written> written_;
};

// The layout a texture is in while shaders use it: one a shader may write
// stays writable, as a draw's layout cannot change inside a render pass.
VkImageLayout ShaderImageLayout(const Texture& texture);

struct ShaderResources {
  VkDevice device = VK_NULL_HANDLE;
  VkCommandBuffer commands = VK_NULL_HANDLE;
  VkPipelineBindPoint bind_point = VK_PIPELINE_BIND_POINT_GRAPHICS;
  const ShaderLayout* layout = nullptr;
  const Bindings* bindings = nullptr;
  DescriptorArena* arena = nullptr;
  std::vector<std::shared_ptr<const void>>* keep = nullptr;
  std::vector<std::shared_ptr<Texture>>* textures = nullptr;
};

// `kinds` has a bit per air::SlotKind. Fails for a slot the shaders read unbound.
Result<void> BindSets(const ShaderResources& resources, std::uint32_t kinds);
// Fails for an offset a shader cannot address: not a multiple of 4, or 4 GiB on.
Result<void> PushBufferOffsets(const ShaderResources& resources);

}

#endif
