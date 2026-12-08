// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_UPSCALE_VULKAN_PARTS_H_
#define NIGHTCAP_SRC_UPSCALE_VULKAN_PARTS_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "nightcap/base/result.h"

// The Vulkan pieces SGSR 2 and FSR 3.1 both build their passes from.
namespace nightcap::upscale::parts {

inline constexpr std::uint32_t kGroup = 8;

inline std::uint32_t Groups(std::uint32_t size, std::uint32_t group = kGroup) { return (size + group - 1) / group; }

Result<VkShaderModule> Module(VkDevice device, std::span<const std::uint32_t> words);
Result<VkPipeline> Compute(VkDevice device, VkPipelineLayout layout, std::span<const std::uint32_t> words,
                           const VkSpecializationInfo* specialization = nullptr);

struct Binding {
    std::uint32_t binding;
    VkDescriptorType type;
};

Result<VkDescriptorSetLayout> SetLayout(VkDevice device, std::span<const Binding> bindings, VkShaderStageFlags stages);
Result<VkPipelineLayout> PipelineLayout(VkDevice device, VkDescriptorSetLayout set, std::uint32_t push_bytes,
                                        VkShaderStageFlags push_stages);
Result<VkSampler> Sampler(VkDevice device, VkFilter filter);

void Barrier(VkCommandBuffer commands, VkPipelineStageFlags2 from, VkPipelineStageFlags2 to);
// Images the upscalers own stay in GENERAL, read and written alike.
void ToGeneral(VkCommandBuffer commands, std::span<const VkImage> images);

class Writes {
public:
    Writes& Buffer(VkDescriptorSet set, std::uint32_t binding, VkBuffer buffer, VkDeviceSize offset, VkDeviceSize size,
                   VkDescriptorType type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
    Writes& Sampled(VkDescriptorSet set, std::uint32_t binding, VkSampler sampler, VkImageView view,
                    VkImageLayout layout);
    // A sampled image without its sampler, as FidelityFX's shaders take them.
    Writes& Texture(VkDescriptorSet set, std::uint32_t binding, VkImageView view,
                    VkImageLayout layout = VK_IMAGE_LAYOUT_GENERAL);
    Writes& Storage(VkDescriptorSet set, std::uint32_t binding, VkImageView view);
    Writes& Sampler(VkDescriptorSet set, std::uint32_t binding, VkSampler sampler);
    void Send(VkDevice device);

private:
    Writes& Image(VkDescriptorSet set, std::uint32_t binding, VkDescriptorType type, VkDescriptorImageInfo value);
    VkWriteDescriptorSet& Add(VkDescriptorSet set, std::uint32_t binding, VkDescriptorType type);

    // The writes point into these arrays: sized for FSR 3.1's frame, the larger.
    std::array<VkDescriptorBufferInfo, 16> buffer_infos_{};
    std::array<VkDescriptorImageInfo, 96> image_infos_{};
    std::size_t buffer_count_ = 0;
    std::size_t image_count_ = 0;
    std::vector<VkWriteDescriptorSet> writes_;
};

}  // namespace nightcap::upscale::parts

#endif
