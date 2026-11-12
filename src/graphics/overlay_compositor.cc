// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/graphics/overlay_compositor.h"

#include <SDL3/SDL_video.h>
#include <vk_mem_alloc.h>

#include <algorithm>
#include <cstring>

namespace nightcap::graphics {
namespace {

#include "overlay_shaders.inc"

constexpr std::uint64_t kFenceTimeoutNs = 1'000'000'000ULL;

bool IsSrgb(VkFormat format) {
  switch (format) {
    case VK_FORMAT_B8G8R8A8_SRGB:
    case VK_FORMAT_R8G8B8A8_SRGB:
    case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
      return true;
    default:
      return false;
  }
}

Result<VkShaderModule> CreateShader(VkDevice device, const std::uint32_t* words, std::size_t bytes) {
  VkShaderModuleCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  info.codeSize = bytes;
  info.pCode = words;
  VkShaderModule module = VK_NULL_HANDLE;
  if (const VkResult result = vkCreateShaderModule(device, &info, nullptr, &module); result != VK_SUCCESS) {
    return VulkanFail("vkCreateShaderModule", result);
  }
  return module;
}

void ImageBarrier(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to,
                  VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage,
                  VkAccessFlags2 dst_access) {
  VkImageMemoryBarrier2 barrier{};
  barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
  barrier.srcStageMask = src_stage;
  barrier.srcAccessMask = src_access;
  barrier.dstStageMask = dst_stage;
  barrier.dstAccessMask = dst_access;
  barrier.oldLayout = from;
  barrier.newLayout = to;
  barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = image;
  barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  VkDependencyInfo dependency{};
  dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  dependency.imageMemoryBarrierCount = 1;
  dependency.pImageMemoryBarriers = &barrier;
  vkCmdPipelineBarrier2(commands, &dependency);
}

}

Result<std::unique_ptr<OverlayCompositor>> OverlayCompositor::Create(const VulkanDevice& device) {
  std::unique_ptr<OverlayCompositor> out(new OverlayCompositor(device));
  NIGHTCAP_TRY_VOID(out->Init());
  return out;
}

std::shared_ptr<OverlaySource> OverlayCompositor::Showing(SDL_Window* window, VkExtent2D extent) {
  std::shared_ptr<OverlaySource> source = CurrentOverlaySource();
  if (source == nullptr) return nullptr;
  const float scale = window != nullptr ? SDL_GetWindowPixelDensity(window) : 1.0F;
  source->NoteView(extent.width, extent.height, scale > 0.0F ? scale : 1.0F);
  return source->Visible() ? source : nullptr;
}

Result<void> OverlayCompositor::Init() {
  const VkDevice device = device_.device();
  NIGHTCAP_TRY(vertex, CreateShader(device, kOverlayVertex, sizeof kOverlayVertex));
  vertex_ = vertex;
  NIGHTCAP_TRY(fragment, CreateShader(device, kOverlayFragment, sizeof kOverlayFragment));
  fragment_ = fragment;

  VkSamplerCreateInfo sampler{};
  sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  sampler.magFilter = VK_FILTER_NEAREST;
  sampler.minFilter = VK_FILTER_NEAREST;
  sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  if (const VkResult result = vkCreateSampler(device, &sampler, nullptr, &sampler_); result != VK_SUCCESS) {
    return VulkanFail("vkCreateSampler", result);
  }

  VkDescriptorSetLayoutBinding binding{};
  binding.binding = 0;
  binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  binding.descriptorCount = 1;
  binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  binding.pImmutableSamplers = &sampler_;
  VkDescriptorSetLayoutCreateInfo set_layout{};
  set_layout.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  set_layout.bindingCount = 1;
  set_layout.pBindings = &binding;
  if (const VkResult result = vkCreateDescriptorSetLayout(device, &set_layout, nullptr, &set_layout_);
      result != VK_SUCCESS) {
    return VulkanFail("vkCreateDescriptorSetLayout", result);
  }

  VkPushConstantRange push{};
  push.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  push.size = 2 * sizeof(std::int32_t);
  VkPipelineLayoutCreateInfo layout{};
  layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  layout.setLayoutCount = 1;
  layout.pSetLayouts = &set_layout_;
  layout.pushConstantRangeCount = 1;
  layout.pPushConstantRanges = &push;
  if (const VkResult result = vkCreatePipelineLayout(device, &layout, nullptr, &layout_); result != VK_SUCCESS) {
    return VulkanFail("vkCreatePipelineLayout", result);
  }

  VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
  VkDescriptorPoolCreateInfo pool{};
  pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pool.maxSets = 1;
  pool.poolSizeCount = 1;
  pool.pPoolSizes = &size;
  if (const VkResult result = vkCreateDescriptorPool(device, &pool, nullptr, &pool_); result != VK_SUCCESS) {
    return VulkanFail("vkCreateDescriptorPool", result);
  }
  VkDescriptorSetAllocateInfo allocate{};
  allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  allocate.descriptorPool = pool_;
  allocate.descriptorSetCount = 1;
  allocate.pSetLayouts = &set_layout_;
  if (const VkResult result = vkAllocateDescriptorSets(device, &allocate, &set_); result != VK_SUCCESS) {
    return VulkanFail("vkAllocateDescriptorSets", result);
  }

  VkCommandPoolCreateInfo commands{};
  commands.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  commands.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  commands.queueFamilyIndex = device_.queue_family();
  if (const VkResult result = vkCreateCommandPool(device, &commands, nullptr, &command_pool_); result != VK_SUCCESS) {
    return VulkanFail("vkCreateCommandPool", result);
  }
  return {};
}

OverlayCompositor::~OverlayCompositor() {
  const VkDevice device = device_.device();
  for (Slot& slot : slots_) {
    if (slot.fence != VK_NULL_HANDLE) {
      vkWaitForFences(device, 1, &slot.fence, VK_TRUE, kFenceTimeoutNs);
      vkDestroyFence(device, slot.fence, nullptr);
    }
    if (slot.done != VK_NULL_HANDLE) vkDestroySemaphore(device, slot.done, nullptr);
    if (slot.staging != VK_NULL_HANDLE) vmaDestroyBuffer(device_.allocator(), slot.staging, slot.staging_memory);
  }
  DestroyTexture();
  if (command_pool_ != VK_NULL_HANDLE) vkDestroyCommandPool(device, command_pool_, nullptr);
  if (pool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device, pool_, nullptr);
  if (pipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device, pipeline_, nullptr);
  if (layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, layout_, nullptr);
  if (set_layout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, set_layout_, nullptr);
  if (sampler_ != VK_NULL_HANDLE) vkDestroySampler(device, sampler_, nullptr);
  if (fragment_ != VK_NULL_HANDLE) vkDestroyShaderModule(device, fragment_, nullptr);
  if (vertex_ != VK_NULL_HANDLE) vkDestroyShaderModule(device, vertex_, nullptr);
}

Result<void> OverlayCompositor::EnsurePipeline(VkFormat format) {
  if (pipeline_ != VK_NULL_HANDLE && pipeline_format_ == format) return {};
  if (pipeline_ != VK_NULL_HANDLE) {
    vkQueueWaitIdle(device_.queue());
    vkDestroyPipeline(device_.device(), pipeline_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
  }
  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = vertex_;
  stages[0].pName = "main";
  stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = fragment_;
  stages[1].pName = "main";
  VkPipelineVertexInputStateCreateInfo vertex_input{};
  vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  VkPipelineInputAssemblyStateCreateInfo assembly{};
  assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo viewport{};
  viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  viewport.viewportCount = 1;
  viewport.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo raster{};
  raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  raster.polygonMode = VK_POLYGON_MODE_FILL;
  raster.cullMode = VK_CULL_MODE_NONE;
  raster.lineWidth = 1.0F;
  VkPipelineMultisampleStateCreateInfo multisample{};
  multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState blend{};
  blend.blendEnable = VK_TRUE;
  blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
  blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  blend.colorBlendOp = VK_BLEND_OP_ADD;
  blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
  blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  blend.alphaBlendOp = VK_BLEND_OP_ADD;
  blend.colorWriteMask =
      VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo blending{};
  blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  blending.attachmentCount = 1;
  blending.pAttachments = &blend;
  const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{};
  dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = dynamic_states;
  VkPipelineRenderingCreateInfo rendering{};
  rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachmentFormats = &format;
  VkGraphicsPipelineCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  info.pNext = &rendering;
  info.stageCount = 2;
  info.pStages = stages;
  info.pVertexInputState = &vertex_input;
  info.pInputAssemblyState = &assembly;
  info.pViewportState = &viewport;
  info.pRasterizationState = &raster;
  info.pMultisampleState = &multisample;
  info.pColorBlendState = &blending;
  info.pDynamicState = &dynamic;
  info.layout = layout_;
  if (const VkResult result = vkCreateGraphicsPipelines(device_.device(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline_);
      result != VK_SUCCESS) {
    return VulkanFail("vkCreateGraphicsPipelines", result);
  }
  pipeline_format_ = format;
  return {};
}

void OverlayCompositor::DestroyTexture() {
  if (texture_view_ != VK_NULL_HANDLE) vkDestroyImageView(device_.device(), texture_view_, nullptr);
  if (texture_ != VK_NULL_HANDLE) vmaDestroyImage(device_.allocator(), texture_, texture_memory_);
  texture_view_ = VK_NULL_HANDLE;
  texture_ = VK_NULL_HANDLE;
  texture_memory_ = nullptr;
  texture_width_ = 0;
  texture_height_ = 0;
}

Result<void> OverlayCompositor::EnsureTexture(VkFormat format) {
  if (texture_ != VK_NULL_HANDLE && texture_format_ == format && texture_width_ >= image_.width &&
      texture_height_ >= image_.height) {
    return {};
  }
  if (texture_ != VK_NULL_HANDLE) vkQueueWaitIdle(device_.queue());
  DestroyTexture();
  VkImageCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = format;
  info.extent = {std::max(image_.width, 64U), std::max(image_.height, 64U), 1};
  info.mipLevels = 1;
  info.arrayLayers = 1;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO;
  if (const VkResult result =
          vmaCreateImage(device_.allocator(), &info, &allocation, &texture_, &texture_memory_, nullptr);
      result != VK_SUCCESS) {
    return VulkanFail("vmaCreateImage", result);
  }
  texture_format_ = format;
  texture_width_ = info.extent.width;
  texture_height_ = info.extent.height;
  VkImageViewCreateInfo view{};
  view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  view.image = texture_;
  view.viewType = VK_IMAGE_VIEW_TYPE_2D;
  view.format = format;
  view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  if (const VkResult result = vkCreateImageView(device_.device(), &view, nullptr, &texture_view_);
      result != VK_SUCCESS) {
    return VulkanFail("vkCreateImageView", result);
  }
  VkDescriptorImageInfo image{};
  image.imageView = texture_view_;
  image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  VkWriteDescriptorSet write{};
  write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  write.dstSet = set_;
  write.descriptorCount = 1;
  write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  write.pImageInfo = &image;
  vkUpdateDescriptorSets(device_.device(), 1, &write, 0, nullptr);
  uploaded_ = 0;
  return {};
}

Result<OverlayCompositor::Slot*> OverlayCompositor::EnsureSlot(std::uint32_t index) {
  if (index >= slots_.size()) slots_.resize(index + 1);
  Slot& slot = slots_[index];
  if (slot.commands != VK_NULL_HANDLE) return &slot;
  const VkDevice device = device_.device();
  VkCommandBufferAllocateInfo allocate{};
  allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  allocate.commandPool = command_pool_;
  allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  allocate.commandBufferCount = 1;
  if (const VkResult result = vkAllocateCommandBuffers(device, &allocate, &slot.commands); result != VK_SUCCESS) {
    return VulkanFail("vkAllocateCommandBuffers", result);
  }
  VkFenceCreateInfo fence{};
  fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
  if (const VkResult result = vkCreateFence(device, &fence, nullptr, &slot.fence); result != VK_SUCCESS) {
    return VulkanFail("vkCreateFence", result);
  }
  VkSemaphoreCreateInfo semaphore{};
  semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
  if (const VkResult result = vkCreateSemaphore(device, &semaphore, nullptr, &slot.done); result != VK_SUCCESS) {
    return VulkanFail("vkCreateSemaphore", result);
  }
  return &slot;
}

Result<void> OverlayCompositor::EnsureStaging(Slot& slot, VkDeviceSize size) {
  if (slot.staging_size >= size) return {};
  if (slot.staging != VK_NULL_HANDLE) vmaDestroyBuffer(device_.allocator(), slot.staging, slot.staging_memory);
  slot.staging = VK_NULL_HANDLE;
  slot.staging_size = 0;
  VkBufferCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  info.size = size;
  info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO;
  allocation.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  VmaAllocationInfo allocated{};
  if (const VkResult result =
          vmaCreateBuffer(device_.allocator(), &info, &allocation, &slot.staging, &slot.staging_memory, &allocated);
      result != VK_SUCCESS) {
    return VulkanFail("vmaCreateBuffer", result);
  }
  slot.mapped = allocated.pMappedData;
  slot.staging_size = size;
  return {};
}

Result<VkSemaphore> OverlayCompositor::Draw(const VulkanSwapchain::Frame& frame, OverlaySource& source) {
  source.Take(image_.revision, &image_);
  if (image_.revision == 0 || image_.width == 0 || image_.height == 0 ||
      image_.rgba.size() < std::size_t{image_.width} * image_.height * 4) {
    return frame.rendered;
  }
  const std::int64_t left = std::max<std::int64_t>(image_.x, 0);
  const std::int64_t top = std::max<std::int64_t>(image_.y, 0);
  const std::int64_t right = std::min<std::int64_t>(std::int64_t{image_.x} + image_.width, frame.extent.width);
  const std::int64_t bottom = std::min<std::int64_t>(std::int64_t{image_.y} + image_.height, frame.extent.height);
  if (right <= left || bottom <= top) return frame.rendered;

  NIGHTCAP_TRY_VOID(EnsurePipeline(frame.format));
  const VkFormat texture_format = IsSrgb(frame.format) ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
  NIGHTCAP_TRY_VOID(EnsureTexture(texture_format));
  NIGHTCAP_TRY(slot, EnsureSlot(frame.index));
  const VkDevice device = device_.device();
  if (const VkResult result = vkWaitForFences(device, 1, &slot->fence, VK_TRUE, kFenceTimeoutNs);
      result != VK_SUCCESS) {
    return VulkanFail("vkWaitForFences", result);
  }
  const bool upload = uploaded_ != image_.revision;
  const VkDeviceSize bytes = VkDeviceSize{image_.width} * image_.height * 4;
  if (upload) {
    NIGHTCAP_TRY_VOID(EnsureStaging(*slot, bytes));
    std::memcpy(slot->mapped, image_.rgba.data(), bytes);
    vmaFlushAllocation(device_.allocator(), slot->staging_memory, 0, bytes);
  }

  VkCommandBuffer commands = slot->commands;
  vkResetCommandBuffer(commands, 0);
  VkCommandBufferBeginInfo begin{};
  begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(commands, &begin);
  if (upload) {
    ImageBarrier(commands, texture_, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COPY_BIT,
                 VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {image_.width, image_.height, 1};
    vkCmdCopyBufferToImage(commands, slot->staging, texture_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    ImageBarrier(commands, texture_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                 VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  }
  ImageBarrier(commands, frame.image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
  const VkRect2D area{{static_cast<std::int32_t>(left), static_cast<std::int32_t>(top)},
                      {static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top)}};
  VkRenderingAttachmentInfo target{};
  target.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
  target.imageView = frame.view;
  target.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  target.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  target.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo rendering{};
  rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
  rendering.renderArea = area;
  rendering.layerCount = 1;
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachments = &target;
  vkCmdBeginRendering(commands, &rendering);
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
  const VkViewport viewport{0.0F, 0.0F, static_cast<float>(frame.extent.width), static_cast<float>(frame.extent.height),
                            0.0F, 1.0F};
  vkCmdSetViewport(commands, 0, 1, &viewport);
  vkCmdSetScissor(commands, 0, 1, &area);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set_, 0, nullptr);
  const std::int32_t origin[2] = {image_.x, image_.y};
  vkCmdPushConstants(commands, layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof origin, origin);
  vkCmdDraw(commands, 3, 1, 0, 0);
  vkCmdEndRendering(commands);
  ImageBarrier(commands, frame.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
               VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE);
  if (const VkResult result = vkEndCommandBuffer(commands); result != VK_SUCCESS) {
    return VulkanFail("vkEndCommandBuffer", result);
  }

  VkSemaphoreSubmitInfo wait{};
  wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
  wait.semaphore = frame.rendered;
  wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
  VkSemaphoreSubmitInfo signal{};
  signal.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
  signal.semaphore = slot->done;
  signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  VkCommandBufferSubmitInfo command{};
  command.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
  command.commandBuffer = commands;
  VkSubmitInfo2 submit{};
  submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
  submit.waitSemaphoreInfoCount = 1;
  submit.pWaitSemaphoreInfos = &wait;
  submit.commandBufferInfoCount = 1;
  submit.pCommandBufferInfos = &command;
  submit.signalSemaphoreInfoCount = 1;
  submit.pSignalSemaphoreInfos = &signal;
  vkResetFences(device, 1, &slot->fence);
  if (const VkResult result = vkQueueSubmit2(device_.queue(), 1, &submit, slot->fence); result != VK_SUCCESS) {
    vkDestroyFence(device, slot->fence, nullptr);
    VkFenceCreateInfo signaled{};
    signaled.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    signaled.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    if (vkCreateFence(device, &signaled, nullptr, &slot->fence) != VK_SUCCESS) slot->fence = VK_NULL_HANDLE;
    return VulkanFail("vkQueueSubmit2", result);
  }
  if (upload) uploaded_ = image_.revision;
  return slot->done;
}

}
