// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/overlay_compositor.h"

#include <SDL3/SDL_video.h>
#include <vk_mem_alloc.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace nightcap::graphics {
namespace {

#include "overlay_shaders.inc"

constexpr std::uint64_t kFenceTimeoutNs = 1'000'000'000ULL;
constexpr std::uint32_t kScaleRefreshFrames = 120;

constexpr std::size_t kFewestPieces = 32;

// As overlay_vert.glsl reads it, one per quad.
struct PlacedPiece {
    std::array<std::int32_t, 4> box{};
    std::array<std::int32_t, 4> from{};
    float opacity = 1.0F;
};

constexpr std::size_t PiecesAt(std::size_t layer, std::size_t pieces_per_layer) {
    return kMaxOverlayLayers * sizeof(VkDrawIndirectCommand) + layer * pieces_per_layer * sizeof(PlacedPiece);
}

std::uint64_t NowNs() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

bool IsSrgb(VkFormat format) {
    switch (format) {
    case VK_FORMAT_B8G8R8A8_SRGB:
    case VK_FORMAT_R8G8B8A8_SRGB:
    case VK_FORMAT_A8B8G8R8_SRGB_PACK32: return true;
    default: return false;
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

float WindowScale(SDL_Window* window, VkExtent2D extent) {
    struct Cached {
        SDL_Window* window = nullptr;
        VkExtent2D extent{};
        float scale = 1.0F;
        std::uint32_t frames = 0;
    };
    thread_local Cached cached;
    if (cached.window == window && cached.extent.width == extent.width && cached.extent.height == extent.height &&
        ++cached.frames < kScaleRefreshFrames) {
        return cached.scale;
    }
    const float scale = window != nullptr ? SDL_GetWindowDisplayScale(window) : 1.0F;
    cached = Cached{window, extent, scale > 0.0F && std::isfinite(scale) ? scale : 1.0F, 0};
    return cached.scale;
}

}

Result<std::unique_ptr<OverlayCompositor>> OverlayCompositor::Create(const VulkanDevice& device) {
    std::unique_ptr<OverlayCompositor> out(new OverlayCompositor(device));
    NIGHTCAP_TRY_VOID(out->Init());
    return out;
}

std::shared_ptr<const OverlayFrame> OverlayCompositor::Showing(SDL_Window* window, VkExtent2D extent) {
    if (!HasOverlaySource()) return nullptr;
    std::shared_ptr<OverlaySource> source = CurrentOverlaySource();
    if (source == nullptr) return nullptr;
    source->NoteView(extent.width, extent.height, WindowScale(window, extent));
    return source->Frame();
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
    push.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    push.size = 2 * sizeof(float);
    VkPipelineLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &set_layout_;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &push;
    if (const VkResult result = vkCreatePipelineLayout(device, &layout, nullptr, &layout_); result != VK_SUCCESS) {
        return VulkanFail("vkCreatePipelineLayout", result);
    }

    VkCommandPoolCreateInfo commands{};
    commands.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    commands.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    commands.queueFamilyIndex = device_.queue_family();
    if (const VkResult result = vkCreateCommandPool(device, &commands, nullptr, &command_pool_); result != VK_SUCCESS) {
        return VulkanFail("vkCreateCommandPool", result);
    }

    if (const char* every = std::getenv("NIGHTCAP_MEMORY_REPORT"); every != nullptr) {
        const unsigned long seconds = std::strtoul(every, nullptr, 10);
        report_.enabled = true;
        report_.interval_ns = std::max<std::uint64_t>(seconds, 1) * 1'000'000'000ULL;
        report_.started_ns = NowNs();
    }
    return {};
}

OverlayCompositor::~OverlayCompositor() {
    const VkDevice device = device_.device();
    for (Slot& slot : slots_) {
        (void)slot.use.Wait(device, kFenceTimeoutNs);
        for (Texture& texture : slot.textures) DestroyTexture(texture);
        if (slot.pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(device, slot.pool, nullptr);
        if (slot.placed != VK_NULL_HANDLE) vmaDestroyBuffer(device_.allocator(), slot.placed, slot.placed_memory);
        if (slot.staging != VK_NULL_HANDLE) vmaDestroyBuffer(device_.allocator(), slot.staging, slot.staging_memory);
    }
    if (command_pool_ != VK_NULL_HANDLE) vkDestroyCommandPool(device, command_pool_, nullptr);
    for (const Pipeline& pipeline : pipelines_) vkDestroyPipeline(device, pipeline.pipeline, nullptr);
    if (layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, layout_, nullptr);
    if (set_layout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, set_layout_, nullptr);
    if (sampler_ != VK_NULL_HANDLE) vkDestroySampler(device, sampler_, nullptr);
    if (fragment_ != VK_NULL_HANDLE) vkDestroyShaderModule(device, fragment_, nullptr);
    if (vertex_ != VK_NULL_HANDLE) vkDestroyShaderModule(device, vertex_, nullptr);
}

Result<VkPipeline> OverlayCompositor::PipelineFor(VkFormat format) {
    for (const Pipeline& made : pipelines_) {
        if (made.format == format) return made.pipeline;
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
    const VkVertexInputBindingDescription per_piece{0, sizeof(PlacedPiece), VK_VERTEX_INPUT_RATE_INSTANCE};
    const std::array<VkVertexInputAttributeDescription, 3> attributes = {
        {{0, 0, VK_FORMAT_R32G32B32A32_SINT, offsetof(PlacedPiece, box)},
         {1, 0, VK_FORMAT_R32G32B32A32_SINT, offsetof(PlacedPiece, from)},
         {2, 0, VK_FORMAT_R32_SFLOAT, offsetof(PlacedPiece, opacity)}}};
    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = 1;
    vertex_input.pVertexBindingDescriptions = &per_piece;
    vertex_input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
    vertex_input.pVertexAttributeDescriptions = attributes.data();
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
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
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (const VkResult result =
            vkCreateGraphicsPipelines(device_.device(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
        result != VK_SUCCESS) {
        return VulkanFail("vkCreateGraphicsPipelines", result);
    }
    pipelines_.push_back({format, pipeline});
    return pipeline;
}

void OverlayCompositor::DestroyTexture(Texture& texture) {
    if (texture.view != VK_NULL_HANDLE) vkDestroyImageView(device_.device(), texture.view, nullptr);
    if (texture.image != VK_NULL_HANDLE) vmaDestroyImage(device_.allocator(), texture.image, texture.memory);
    texture.view = VK_NULL_HANDLE;
    texture.image = VK_NULL_HANDLE;
    texture.memory = nullptr;
    texture.state = {};
}

Result<void> OverlayCompositor::RecreateTexture(Texture& texture, LayerExtent extent, VkFormat format) {
    DestroyTexture(texture);
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {extent.width, extent.height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO;
    if (const VkResult result =
            vmaCreateImage(device_.allocator(), &info, &allocation, &texture.image, &texture.memory, nullptr);
        result != VK_SUCCESS) {
        return VulkanFail("vmaCreateImage", result);
    }
    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = texture.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (const VkResult result = vkCreateImageView(device_.device(), &view, nullptr, &texture.view);
        result != VK_SUCCESS) {
        return VulkanFail("vkCreateImageView", result);
    }
    VkDescriptorImageInfo image{};
    image.imageView = texture.view;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = texture.set;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(device_.device(), 1, &write, 0, nullptr);
    texture.state = {0, extent.width, extent.height, static_cast<std::uint32_t>(format)};
    return {};
}

Result<OverlayCompositor::Slot*> OverlayCompositor::EnsureSlot(std::uint32_t index) {
    if (index >= slots_.size()) slots_.resize(index + 1);
    Slot& slot = slots_[index];
    if (slot.pool != VK_NULL_HANDLE) return &slot;
    const VkDevice device = device_.device();
    VkCommandBufferAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate.commandPool = command_pool_;
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate.commandBufferCount = static_cast<std::uint32_t>(slot.commands.size());
    if (const VkResult result = vkAllocateCommandBuffers(device, &allocate, slot.commands.data());
        result != VK_SUCCESS) {
        return VulkanFail("vkAllocateCommandBuffers", result);
    }
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxOverlayLayers};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = kMaxOverlayLayers;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &size;
    if (const VkResult result = vkCreateDescriptorPool(device, &pool, nullptr, &slot.pool); result != VK_SUCCESS) {
        return VulkanFail("vkCreateDescriptorPool", result);
    }
    std::array<VkDescriptorSetLayout, kMaxOverlayLayers> layouts;
    layouts.fill(set_layout_);
    std::array<VkDescriptorSet, kMaxOverlayLayers> sets{};
    VkDescriptorSetAllocateInfo sets_info{};
    sets_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    sets_info.descriptorPool = slot.pool;
    sets_info.descriptorSetCount = kMaxOverlayLayers;
    sets_info.pSetLayouts = layouts.data();
    if (const VkResult result = vkAllocateDescriptorSets(device, &sets_info, sets.data()); result != VK_SUCCESS) {
        return VulkanFail("vkAllocateDescriptorSets", result);
    }
    for (std::size_t i = 0; i < kMaxOverlayLayers; ++i) slot.textures[i].set = sets[i];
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

Result<void> OverlayCompositor::EnsurePlaced(Slot& slot, std::size_t pieces) {
    if (slot.pieces_per_layer >= pieces) return {};
    pieces = std::bit_ceil(std::max(pieces, kFewestPieces));
    if (slot.placed != VK_NULL_HANDLE) vmaDestroyBuffer(device_.allocator(), slot.placed, slot.placed_memory);
    slot.placed = VK_NULL_HANDLE;
    slot.pieces_per_layer = 0;
    slot.recorded.reset();
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = PiecesAt(kMaxOverlayLayers, pieces);
    info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO;
    allocation.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    allocation.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VmaAllocationInfo allocated{};
    if (const VkResult result =
            vmaCreateBuffer(device_.allocator(), &info, &allocation, &slot.placed, &slot.placed_memory, &allocated);
        result != VK_SUCCESS) {
        return VulkanFail("vmaCreateBuffer", result);
    }
    slot.placed_at = allocated.pMappedData;
    slot.pieces_per_layer = pieces;
    return {};
}

Result<std::span<const VkCommandBuffer>> OverlayCompositor::Prepare(const VulkanSwapchain::Frame& frame,
                                                                    std::shared_ptr<const OverlayFrame> overlay) {
    const std::uint64_t started_ns = report_.enabled ? NowNs() : 0;
    if (frame.index < slots_.size()) {
        const Slot& slot = slots_[frame.index];
        if (slot.shown == overlay && slot.recorded && slot.recorded->image == frame.image &&
            slot.recorded->generation == frame.generation) {
            NoteCost(started_ns, true);
            return std::span(slot.commands).last(1);
        }
    }
    Result<std::span<const VkCommandBuffer>> commands = Update(frame, std::move(overlay));
    NoteCost(started_ns, commands && !commands->empty());
    return commands;
}

Result<std::span<const VkCommandBuffer>> OverlayCompositor::Update(const VulkanSwapchain::Frame& frame,
                                                                   std::shared_ptr<const OverlayFrame> overlay) {
    struct Visible {
        std::size_t index = 0;
        LayerClip clip;
        bool upload = false;
        VkDeviceSize offset = 0;
    };
    std::array<Visible, kMaxOverlayLayers> found{};
    std::size_t count = 0, pieces = 0;
    Recorded wanted{frame.image, frame.generation, frame.format, {frame.extent.width, frame.extent.height}, {}, 0};
    std::int64_t left = frame.extent.width, top = frame.extent.height, right = 0, bottom = 0;
    for (std::size_t i = 0; i < std::min(overlay->count, kMaxOverlayLayers); ++i) {
        const std::optional<LayerClip> clip = ClipLayer(overlay->layers[i], frame.extent.width, frame.extent.height);
        if (!clip) continue;
        found[count++] = Visible{i, *clip, false, 0};
        pieces = std::max(pieces, DrawCount(overlay->layers[i]));
        wanted.layers |= 1U << i;
        left = std::min<std::int64_t>(left, clip->left);
        top = std::min<std::int64_t>(top, clip->top);
        right = std::max<std::int64_t>(right, std::int64_t{clip->left} + clip->width);
        bottom = std::max<std::int64_t>(bottom, std::int64_t{clip->top} + clip->height);
    }
    if (count == 0) return std::span<const VkCommandBuffer>{};
    const std::span<Visible> visible(found.data(), count);
    wanted.area = {
        static_cast<std::int32_t>(left), static_cast<std::int32_t>(top), static_cast<std::uint32_t>(right - left),
        static_cast<std::uint32_t>(bottom - top)};

    NIGHTCAP_TRY(slot, EnsureSlot(frame.index));
    slot->shown.reset();
    if (const VkResult result = slot->use.Wait(device_.device(), kFenceTimeoutNs); result != VK_SUCCESS) {
        return VulkanFail("waiting for the last overlay", result);
    }

    const VkFormat texture_format = IsSrgb(frame.format) ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    VkDeviceSize needed = 0;
    for (Visible& layer : visible) {
        Texture& texture = slot->textures[layer.index];
        const OverlayBitmap& bitmap = *overlay->layers[layer.index].bitmap;
        const LayerAction action = PlanLayer(texture.state, bitmap, static_cast<std::uint32_t>(texture_format));
        if (action == LayerAction::kKeep) continue;
        if (action == LayerAction::kRecreate) {
            // Its descriptor is written again, which ends the commands that use it.
            slot->recorded.reset();
            NIGHTCAP_TRY_VOID(RecreateTexture(texture, GrownExtent(bitmap.width, bitmap.height), texture_format));
        }
        texture.state.id = 0;
        texture.uploading = bitmap.id;
        layer.upload = true;
        layer.offset = needed;
        needed += VkDeviceSize{bitmap.width} * bitmap.height * 4;
        ++report_.uploads;
    }
    report_.bytes += needed;
    if (needed > 0) {
        NIGHTCAP_TRY_VOID(EnsureStaging(*slot, needed));
        const VkCommandBuffer uploads = slot->commands[0];
        vkResetCommandBuffer(uploads, 0);
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(uploads, &begin);
        for (const Visible& layer : visible) {
            if (!layer.upload) continue;
            const OverlayBitmap& bitmap = *overlay->layers[layer.index].bitmap;
            std::memcpy(static_cast<std::uint8_t*>(slot->mapped) + layer.offset, bitmap.rgba.data(),
                        std::size_t{bitmap.width} * bitmap.height * 4);
            const VkImage image = slot->textures[layer.index].image;
            ImageBarrier(uploads, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COPY_BIT,
                         VK_ACCESS_2_TRANSFER_WRITE_BIT);
            VkBufferImageCopy region{};
            region.bufferOffset = layer.offset;
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {bitmap.width, bitmap.height, 1};
            vkCmdCopyBufferToImage(uploads, slot->staging, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            ImageBarrier(uploads, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                         VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        }
        vmaFlushAllocation(device_.allocator(), slot->staging_memory, 0, needed);
        if (const VkResult result = vkEndCommandBuffer(uploads); result != VK_SUCCESS) {
            return VulkanFail("vkEndCommandBuffer", result);
        }
    }

    NIGHTCAP_TRY_VOID(EnsurePlaced(*slot, pieces));
    auto* const placed_at = static_cast<std::uint8_t*>(slot->placed_at);
    for (const Visible& layer : visible) {
        const OverlayLayer& drawn = overlay->layers[layer.index];
        auto* const to = placed_at + PiecesAt(layer.index, slot->pieces_per_layer);
        std::uint32_t shown = 0;
        for (std::size_t i = 0; i < DrawCount(drawn); ++i) {
            const std::optional<LayerDraw> draw = DrawAt(drawn, layer.clip, i);
            if (!draw) continue;
            const PlacedPiece piece{
                {draw->clip.left, draw->clip.top, static_cast<std::int32_t>(draw->clip.width),
                 static_cast<std::int32_t>(draw->clip.height)},
                {draw->origin_x, draw->origin_y, draw->last_x, draw->last_y},
                std::clamp(draw->opacity, 0.0F, 1.0F)};
            std::memcpy(to + shown++ * sizeof piece, &piece, sizeof piece);
        }
        const VkDrawIndirectCommand command{4, shown, 0, 0};
        std::memcpy(placed_at + layer.index * sizeof command, &command, sizeof command);
    }
    if (slot->recorded != wanted) {
        slot->recorded = wanted;
        if (Result<void> recorded = RecordDraws(*slot, frame); !recorded) {
            slot->recorded.reset();
            return std::unexpected(recorded.error());
        }
    }
    slot->shown = std::move(overlay);
    return std::span<const VkCommandBuffer>(slot->commands).last(needed > 0 ? 2 : 1);
}

Result<void> OverlayCompositor::RecordDraws(Slot& slot, const VulkanSwapchain::Frame& frame) {
    NIGHTCAP_TRY(pipeline, PipelineFor(frame.format));
    const VkCommandBuffer commands = slot.commands[1];
    vkResetCommandBuffer(commands, 0);
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    // An image can be handed out again before the GPU has finished with its last frame.
    begin.flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT;
    vkBeginCommandBuffer(commands, &begin);
    ImageBarrier(commands, frame.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    const LayerClip& area = slot.recorded->area;
    VkRenderingAttachmentInfo target{};
    target.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    target.imageView = frame.view;
    target.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    target.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    target.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = {{area.left, area.top}, {area.width, area.height}};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &target;
    vkCmdBeginRendering(commands, &rendering);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    const std::array<float, 2> view = {static_cast<float>(frame.extent.width), static_cast<float>(frame.extent.height)};
    const VkViewport viewport{0.0F, 0.0F, view[0], view[1], 0.0F, 1.0F};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &rendering.renderArea);
    vkCmdPushConstants(commands, layout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof view, view.data());
    for (std::size_t i = 0; i < kMaxOverlayLayers; ++i) {
        if ((slot.recorded->layers & (1U << i)) == 0) continue;
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &slot.textures[i].set, 0,
                                nullptr);
        const VkDeviceSize pieces_at = PiecesAt(i, slot.pieces_per_layer);
        vkCmdBindVertexBuffers(commands, 0, 1, &slot.placed, &pieces_at);
        vkCmdDrawIndirect(commands, slot.placed, i * sizeof(VkDrawIndirectCommand), 1, 0);
    }
    vkCmdEndRendering(commands);
    ImageBarrier(commands, frame.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE);
    if (const VkResult result = vkEndCommandBuffer(commands); result != VK_SUCCESS) {
        return VulkanFail("vkEndCommandBuffer", result);
    }
    return {};
}

void OverlayCompositor::Submitted(std::uint32_t index, std::optional<GpuUse> use) {
    if (index >= slots_.size()) return;
    Slot& slot = slots_[index];
    if (!use) {
        slot.shown.reset();
        return;
    }
    slot.use = std::move(*use);
    for (Texture& texture : slot.textures) {
        if (const std::uint64_t id = std::exchange(texture.uploading, 0); id != 0) texture.state.id = id;
    }
}

void OverlayCompositor::NoteCost(std::uint64_t started_ns, bool drew) {
    if (!report_.enabled) return;
    const std::uint64_t now = NowNs();
    report_.cpu_ns += now - started_ns;
    ++report_.frames;
    if (drew) ++report_.drawn;
    if (now - report_.started_ns < report_.interval_ns) return;
    const auto frames = static_cast<double>(std::max<std::uint64_t>(report_.frames, 1));
    std::fprintf(
        stderr,
        "[memory] overlay per frame: %.1f us cpu, %.0f bytes uploaded (%llu uploads, %llu of %llu frames drawn)\n",
        static_cast<double>(report_.cpu_ns) / frames / 1e3, static_cast<double>(report_.bytes) / frames,
        static_cast<unsigned long long>(report_.uploads), static_cast<unsigned long long>(report_.drawn),
        static_cast<unsigned long long>(report_.frames));
    report_ = Report{true, report_.interval_ns, now, 0, 0, 0, 0, 0};
}

}
