// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "bindings.h"

#include "nightcap/graphics/chrome_trace_writer.h"

#include <algorithm>
#include <string>

namespace nightcap::metal {
namespace {

using graphics::VulkanFail;

Error Unbound(const char* what, const ShaderLayout::Slot& slot) {
  constexpr const char* kStages[] = {"vertex", "fragment", "kernel"};
  return Error{std::string("the ") + kStages[static_cast<std::size_t>(slot.stage)] + " function reads " + what + " " +
               std::to_string(slot.index) + ", which has nothing usable bound"};
}

std::uint64_t Mix(std::span<const std::uint64_t> words) {
  std::uint64_t hash = 0x9e3779b97f4a7c15ULL;
  for (const std::uint64_t word : words) {
    hash ^= word + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
  }
  return hash;
}

}  // namespace

Result<VkDescriptorSet> DescriptorArena::Allocate(VkDevice device, VkDescriptorSetLayout layout) {
  for (;; ++current_) {
    if (current_ == pools_.size()) {
      // A frame of the client's is a few hundred draws; a pool is one
      // allocation however much of it is used.
      constexpr VkDescriptorPoolSize kSizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1024},
                                                 {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 2048},
                                                 {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 64},
                                                 {VK_DESCRIPTOR_TYPE_SAMPLER, 1024}};
      VkDescriptorPoolCreateInfo info{};
      info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
      info.maxSets = 768;
      info.poolSizeCount = static_cast<std::uint32_t>(std::size(kSizes));
      info.pPoolSizes = kSizes;
      VkDescriptorPool pool = VK_NULL_HANDLE;
      const graphics::TraceScope zone(graphics::ActiveProfileTrace(), "grow descriptor pool", "metal");
      if (const VkResult result = vkCreateDescriptorPool(device, &info, nullptr, &pool); result != VK_SUCCESS) {
        return VulkanFail("vkCreateDescriptorPool", result);
      }
      pools_.push_back(pool);
    }
    VkDescriptorSetAllocateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    info.descriptorPool = pools_[current_];
    info.descriptorSetCount = 1;
    info.pSetLayouts = &layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    const VkResult result = vkAllocateDescriptorSets(device, &info, &set);
    if (result == VK_SUCCESS) return set;
    if (result != VK_ERROR_OUT_OF_POOL_MEMORY && result != VK_ERROR_FRAGMENTED_POOL) {
      return VulkanFail("vkAllocateDescriptorSets", result);
    }
  }
}

VkDescriptorSet DescriptorArena::Find(std::span<const std::uint64_t> contents) const {
  const auto [first, last] = written_.equal_range(Mix(contents));
  for (auto it = first; it != last; ++it) {
    const Written& written = it->second;
    if (written.size == contents.size() &&
        std::equal(contents.begin(), contents.end(), contents_.begin() + written.at)) {
      return written.set;
    }
  }
  return VK_NULL_HANDLE;
}

void DescriptorArena::Remember(std::span<const std::uint64_t> contents, VkDescriptorSet set) {
  const auto at = static_cast<std::uint32_t>(contents_.size());
  contents_.insert(contents_.end(), contents.begin(), contents.end());
  written_.emplace(Mix(contents), Written{at, static_cast<std::uint32_t>(contents.size()), set});
}

void DescriptorArena::Reset(VkDevice device) {
  for (const VkDescriptorPool pool : pools_) vkResetDescriptorPool(device, pool, 0);
  current_ = 0;
  contents_.clear();
  written_.clear();
}

void DescriptorArena::Destroy(VkDevice device) {
  for (const VkDescriptorPool pool : pools_) vkDestroyDescriptorPool(device, pool, nullptr);
  pools_.clear();
}

VkImageLayout ShaderImageLayout(const Texture& texture) {
  return (texture.descriptor().usage & kTextureUsageShaderWrite) != 0 ? VK_IMAGE_LAYOUT_GENERAL
                                                                      : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

Result<void> BindSets(const ShaderResources& resources, std::uint32_t kinds) {
  const ShaderLayout& layout = *resources.layout;
  thread_local std::vector<VkDescriptorBufferInfo> buffers;
  thread_local std::vector<VkDescriptorImageInfo> images;
  thread_local std::vector<VkWriteDescriptorSet> writes;
  thread_local std::vector<std::uint64_t> contents;
  thread_local std::vector<const std::shared_ptr<Buffer>*> used_buffers;
  thread_local std::vector<const std::shared_ptr<Sampler>*> used_samplers;
  // Sized first: the writes point into these.
  if (buffers.size() < layout.slots.size()) {
    buffers.resize(layout.slots.size());
    images.resize(layout.slots.size());
  }
  for (std::uint32_t set = 0; set < layout.sets.size(); ++set) {
    if ((kinds & (1U << set)) == 0) continue;
    writes.clear();
    used_buffers.clear();
    used_samplers.clear();
    contents.assign(1, reinterpret_cast<std::uint64_t>(layout.sets[set]));
    for (std::size_t i = 0; i < layout.slots.size(); ++i) {
      const ShaderLayout::Slot& slot = layout.slots[i];
      if (air::DescriptorSet(slot.kind) != set) continue;
      const StageBindings& bound = (*resources.bindings)[static_cast<std::size_t>(slot.stage)];
      VkWriteDescriptorSet write{};
      write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      write.dstBinding = slot.binding;
      write.descriptorCount = 1;
      if (slot.kind == air::SlotKind::kBuffer) {
        const std::shared_ptr<Buffer>& buffer = bound.buffers[slot.index].buffer;
        if (buffer == nullptr) return std::unexpected(Unbound("buffer", slot));
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        buffers[i] = {buffer->handle(), 0, VK_WHOLE_SIZE};
        write.pBufferInfo = &buffers[i];
        contents.push_back(reinterpret_cast<std::uint64_t>(buffer->handle()));
        used_buffers.push_back(&buffer);
      } else if (slot.kind == air::SlotKind::kTexture) {
        const std::shared_ptr<Texture>& texture = bound.textures[slot.index];
        const bool usable = texture != nullptr && !texture->is_drawable() &&
                            (!slot.storage || (texture->descriptor().usage & kTextureUsageShaderWrite) != 0);
        if (!usable) return std::unexpected(Unbound("texture", slot));
        write.descriptorType = slot.storage ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        images[i] = {VK_NULL_HANDLE, texture->view(), ShaderImageLayout(*texture)};
        write.pImageInfo = &images[i];
        contents.push_back(reinterpret_cast<std::uint64_t>(images[i].imageView));
        contents.push_back(static_cast<std::uint32_t>(images[i].imageLayout));
        std::vector<std::shared_ptr<Texture>>& reads = *resources.textures;
        if (std::find(reads.begin(), reads.end(), texture) == reads.end()) reads.push_back(texture);
      } else {
        const std::shared_ptr<Sampler>& sampler = bound.samplers[slot.index];
        if (sampler == nullptr) return std::unexpected(Unbound("sampler", slot));
        write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        images[i] = {sampler->handle(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        write.pImageInfo = &images[i];
        contents.push_back(reinterpret_cast<std::uint64_t>(images[i].sampler));
        used_samplers.push_back(&sampler);
      }
      contents.push_back((std::uint64_t{write.dstBinding} << 32) | static_cast<std::uint32_t>(write.descriptorType));
      writes.push_back(write);
    }
    if (writes.empty()) continue;
    VkDescriptorSet allocated = resources.arena->Find(contents);
    if (allocated == VK_NULL_HANDLE) {
      NIGHTCAP_TRY(made, resources.arena->Allocate(resources.device, layout.sets[set]));
      allocated = made;
      for (VkWriteDescriptorSet& write : writes) write.dstSet = allocated;
      vkUpdateDescriptorSets(resources.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
      resources.arena->Remember(contents, allocated);
      for (const std::shared_ptr<Buffer>* buffer : used_buffers) resources.keep->push_back(*buffer);
      for (const std::shared_ptr<Sampler>* sampler : used_samplers) resources.keep->push_back(*sampler);
    }
    vkCmdBindDescriptorSets(resources.commands, resources.bind_point, layout.layout, set, 1, &allocated, 0, nullptr);
  }
  return {};
}

Result<void> PushBufferOffsets(const ShaderResources& resources) {
  const ShaderLayout& layout = *resources.layout;
  if (layout.push_bytes == 0) return {};
  std::array<std::uint32_t, 2 * air::kMostBuffersPerStage> offsets{};
  for (const ShaderLayout::Slot& slot : layout.slots) {
    if (slot.kind != air::SlotKind::kBuffer) continue;
    const std::uint64_t offset = (*resources.bindings)[static_cast<std::size_t>(slot.stage)].buffers[slot.index].offset;
    if (offset % 4 != 0 || offset > 0xFFFFFFFFU) return std::unexpected(Unbound("buffer", slot));
    offsets[slot.push_offset / 4] = static_cast<std::uint32_t>(offset);
  }
  vkCmdPushConstants(resources.commands, layout.layout, layout.push_stages, 0, layout.push_bytes, offsets.data());
  return {};
}

}  // namespace nightcap::metal
