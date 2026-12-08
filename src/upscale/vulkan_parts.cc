// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "vulkan_parts.h"

#include "nightcap/graphics/vulkan_device.h"

namespace nightcap::upscale::parts {

using graphics::VulkanFail;

Result<VkShaderModule> Module(VkDevice device, std::span<const std::uint32_t> words) {
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = words.size_bytes();
    info.pCode = words.data();
    VkShaderModule module = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateShaderModule(device, &info, nullptr, &module); result != VK_SUCCESS) {
        return VulkanFail("vkCreateShaderModule", result);
    }
    return module;
}

Result<VkPipeline> Compute(VkDevice device, VkPipelineLayout layout, std::span<const std::uint32_t> words,
                           const VkSpecializationInfo* specialization) {
    NIGHTCAP_TRY(module, Module(device, words));
    VkComputePipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = module;
    info.stage.pName = "main";
    info.stage.pSpecializationInfo = specialization;
    info.layout = layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    const VkResult result = vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
    vkDestroyShaderModule(device, module, nullptr);
    if (result != VK_SUCCESS) return VulkanFail("vkCreateComputePipelines", result);
    return pipeline;
}

Result<VkDescriptorSetLayout> SetLayout(VkDevice device, std::span<const Binding> bindings, VkShaderStageFlags stages) {
    std::vector<VkDescriptorSetLayoutBinding> out;
    for (const Binding& binding : bindings) {
        VkDescriptorSetLayoutBinding one{};
        one.binding = binding.binding;
        one.descriptorType = binding.type;
        one.descriptorCount = 1;
        one.stageFlags = stages;
        out.push_back(one);
    }
    VkDescriptorSetLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    info.bindingCount = static_cast<std::uint32_t>(out.size());
    info.pBindings = out.data();
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateDescriptorSetLayout(device, &info, nullptr, &layout); result != VK_SUCCESS) {
        return VulkanFail("vkCreateDescriptorSetLayout", result);
    }
    return layout;
}

Result<VkPipelineLayout> PipelineLayout(VkDevice device, VkDescriptorSetLayout set, std::uint32_t push_bytes,
                                        VkShaderStageFlags push_stages) {
    VkPushConstantRange push{push_stages, 0, push_bytes};
    VkPipelineLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    info.setLayoutCount = 1;
    info.pSetLayouts = &set;
    info.pushConstantRangeCount = push_bytes != 0 ? 1 : 0;
    info.pPushConstantRanges = &push;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    if (const VkResult result = vkCreatePipelineLayout(device, &info, nullptr, &layout); result != VK_SUCCESS) {
        return VulkanFail("vkCreatePipelineLayout", result);
    }
    return layout;
}

Result<VkSampler> Sampler(VkDevice device, VkFilter filter) {
    VkSamplerCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    info.magFilter = filter;
    info.minFilter = filter;
    info.mipmapMode = filter == VK_FILTER_LINEAR ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.maxLod = VK_LOD_CLAMP_NONE;
    info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler sampler = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateSampler(device, &info, nullptr, &sampler); result != VK_SUCCESS) {
        return VulkanFail("vkCreateSampler", result);
    }
    return sampler;
}

void Barrier(VkCommandBuffer commands, VkPipelineStageFlags2 from, VkPipelineStageFlags2 to) {
    VkMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    barrier.srcStageMask = from;
    barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    barrier.dstStageMask = to;
    barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
}

void ToGeneral(VkCommandBuffer commands, std::span<const VkImage> images) {
    std::vector<VkImageMemoryBarrier2> barriers;
    for (const VkImage image : images) {
        VkImageMemoryBarrier2 barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1};
        barriers.push_back(barrier);
    }
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = static_cast<std::uint32_t>(barriers.size());
    dependency.pImageMemoryBarriers = barriers.data();
    vkCmdPipelineBarrier2(commands, &dependency);
}

Writes& Writes::Buffer(VkDescriptorSet set, std::uint32_t binding, VkBuffer buffer, VkDeviceSize offset,
                       VkDeviceSize size, VkDescriptorType type) {
    VkDescriptorBufferInfo& info = buffer_infos_.at(buffer_count_++);
    info = {buffer, offset, size};
    Add(set, binding, type).pBufferInfo = &info;
    return *this;
}

Writes& Writes::Sampled(VkDescriptorSet set, std::uint32_t binding, VkSampler sampler, VkImageView view,
                        VkImageLayout layout) {
    return Image(set, binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, {sampler, view, layout});
}

Writes& Writes::Texture(VkDescriptorSet set, std::uint32_t binding, VkImageView view, VkImageLayout layout) {
    return Image(set, binding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, {VK_NULL_HANDLE, view, layout});
}

Writes& Writes::Storage(VkDescriptorSet set, std::uint32_t binding, VkImageView view) {
    return Image(set, binding, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, {VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL});
}

Writes& Writes::Sampler(VkDescriptorSet set, std::uint32_t binding, VkSampler sampler) {
    return Image(set, binding, VK_DESCRIPTOR_TYPE_SAMPLER, {sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED});
}

void Writes::Send(VkDevice device) {
    vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes_.size()), writes_.data(), 0, nullptr);
}

Writes& Writes::Image(VkDescriptorSet set, std::uint32_t binding, VkDescriptorType type, VkDescriptorImageInfo value) {
    VkDescriptorImageInfo& info = image_infos_.at(image_count_++);
    info = value;
    Add(set, binding, type).pImageInfo = &info;
    return *this;
}

VkWriteDescriptorSet& Writes::Add(VkDescriptorSet set, std::uint32_t binding, VkDescriptorType type) {
    VkWriteDescriptorSet& write = writes_.emplace_back();
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = set;
    write.dstBinding = binding;
    write.descriptorCount = 1;
    write.descriptorType = type;
    return write;
}

}  // namespace nightcap::upscale::parts
