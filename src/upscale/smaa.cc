// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/smaa.h"

#include <vk_mem_alloc.h>

#include <cstring>
#include <utility>

#include "smaa.inc"
#include "vulkan_parts.h"

namespace nightcap::upscale {

using graphics::VulkanFail;

namespace {

constexpr VkExtent2D kAreaSize{160, 560};
constexpr VkExtent2D kSearchSize{64, 16};
static_assert(sizeof kSmaaAreaTable == std::size_t{160} * 560 * 2);
static_assert(sizeof kSmaaSearchTable == std::size_t{64} * 16);

// SMAA.hlsl's compute passes each cover a 32x16 tile.
constexpr std::uint32_t kTileWidth = 32;
constexpr std::uint32_t kTileHeight = 16;

constexpr VkDescriptorType kUniform = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
constexpr VkDescriptorType kTexture = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
constexpr VkDescriptorType kStorage = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
constexpr VkDescriptorType kSampler = VK_DESCRIPTOR_TYPE_SAMPLER;

// SMAA.hlsl's set 0. Both colour bindings take the same view: the client's
// scene is a UNORM image, so the blend is in gamma space too.
constexpr parts::Binding kBindings[] = {{0, kUniform},  {1, kTexture},  {2, kTexture},  {3, kTexture}, {4, kTexture},
                                        {5, kTexture},  {6, kTexture},  {7, kTexture},  {8, kStorage}, {9, kStorage},
                                        {10, kStorage}, {11, kSampler}, {12, kSampler}, {13, kSampler}};
constexpr VkDescriptorPoolSize kPoolSizes[] = {{kUniform, 1}, {kTexture, 7}, {kStorage, 3}, {kSampler, 3}};
constexpr VkShaderStageFlags kStages = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

// SMAA.hlsl's SMAAParams. The threshold, steps and rounding are upstream's
// shipped settings.
struct Params {
    float screen[4];
    float search[4];
    std::int32_t options[4];
    float low_contrast[4];
    float adaptive[4];
};

bool HasSubgroupBallot(VkPhysicalDevice physical) {
    VkPhysicalDeviceSubgroupProperties subgroup{};
    subgroup.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
    VkPhysicalDeviceProperties2 properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties.pNext = &subgroup;
    vkGetPhysicalDeviceProperties2(physical, &properties);
    constexpr VkSubgroupFeatureFlags kNeeded = VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_BALLOT_BIT;
    return (subgroup.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) != 0 &&
           (subgroup.supportedOperations & kNeeded) == kNeeded;
}

}  // namespace

Result<std::unique_ptr<Smaa>> Smaa::Create(const graphics::VulkanDevice& device) {
    std::unique_ptr<Smaa> made(new Smaa(device));
    NIGHTCAP_TRY_VOID(made->Init());
    return made;
}

Result<void> Smaa::Init() {
    const VkDevice device = device_.device();
    if (device_.features().shaderStorageImageExtendedFormats == VK_FALSE) {
        return fail("SMAA needs 8-bit storage images");
    }
    NIGHTCAP_TRY(linear, parts::Sampler(device, VK_FILTER_LINEAR));
    linear_ = linear;
    NIGHTCAP_TRY(set_layout, parts::SetLayout(device, kBindings, kStages));
    set_layout_ = set_layout;
    NIGHTCAP_TRY(pipeline_layout, parts::PipelineLayout(device, set_layout_, 0, 0));
    pipeline_layout_ = pipeline_layout;
    NIGHTCAP_TRY(edges, parts::Compute(device, pipeline_layout_, kSmaaEdges));
    edges_pipeline_ = edges;
    const std::span<const std::uint32_t> weights_words = HasSubgroupBallot(device_.physical_device())
                                                             ? std::span<const std::uint32_t>(kSmaaWeights)
                                                             : std::span<const std::uint32_t>(kSmaaWeightsNoSubgroups);
    NIGHTCAP_TRY(weights, parts::Compute(device, pipeline_layout_, weights_words));
    weights_pipeline_ = weights;
    NIGHTCAP_TRY(vertex, parts::Module(device, kSmaaResolveVertex));
    vertex_ = vertex;
    NIGHTCAP_TRY(fragment, parts::Module(device, kSmaaResolveFragment));
    fragment_ = fragment;

    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = 1;
    pool.poolSizeCount = static_cast<std::uint32_t>(std::size(kPoolSizes));
    pool.pPoolSizes = kPoolSizes;
    for (VkDescriptorPool& made : pools_) {
        if (const VkResult result = vkCreateDescriptorPool(device, &pool, nullptr, &made); result != VK_SUCCESS) {
            return VulkanFail("vkCreateDescriptorPool", result);
        }
    }

    VkBufferCreateInfo buffer{};
    buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer.size = sizeof(Params);
    buffer.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo local{};
    local.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (const VkResult result =
            vmaCreateBuffer(device_.allocator(), &buffer, &local, &params_, &params_memory_, nullptr);
        result != VK_SUCCESS) {
        return VulkanFail("vmaCreateBuffer", result);
    }

    buffer.size = sizeof kSmaaAreaTable + sizeof kSmaaSearchTable;
    buffer.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo host{};
    host.usage = VMA_MEMORY_USAGE_AUTO;
    host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo mapped{};
    if (const VkResult result =
            vmaCreateBuffer(device_.allocator(), &buffer, &host, &staging_, &staging_memory_, &mapped);
        result != VK_SUCCESS) {
        return VulkanFail("vmaCreateBuffer", result);
    }
    std::memcpy(mapped.pMappedData, kSmaaAreaTable, sizeof kSmaaAreaTable);
    std::memcpy(static_cast<std::byte*>(mapped.pMappedData) + sizeof kSmaaAreaTable, kSmaaSearchTable,
                sizeof kSmaaSearchTable);
    if (const VkResult result = vmaFlushAllocation(device_.allocator(), staging_memory_, 0, VK_WHOLE_SIZE);
        result != VK_SUCCESS) {
        return VulkanFail("vmaFlushAllocation", result);
    }

    constexpr VkImageUsageFlags kTable = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    NIGHTCAP_TRY(area, MakeImage(kAreaSize, VK_FORMAT_R8G8_UNORM, kTable));
    area_ = area;
    NIGHTCAP_TRY(search, MakeImage(kSearchSize, VK_FORMAT_R8_UNORM, kTable));
    search_ = search;
    table_bytes_ = bytes_;
    return {};
}

// The owner has the GPU done with this before it goes.
Smaa::~Smaa() {
    const VkDevice device = device_.device();
    for (Image* image : {&area_, &search_, &edges_, &weights_, &mask_}) Destroy(*image);
    for (Retired& retired : retired_) {
        for (Image& image : retired.images) Destroy(image);
    }
    if (params_ != VK_NULL_HANDLE) vmaDestroyBuffer(device_.allocator(), params_, params_memory_);
    if (staging_ != VK_NULL_HANDLE) vmaDestroyBuffer(device_.allocator(), staging_, staging_memory_);
    for (const VkDescriptorPool pool : pools_) {
        if (pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(device, pool, nullptr);
    }
    for (const Pipeline& made : resolves_) vkDestroyPipeline(device, made.pipeline, nullptr);
    for (const VkPipeline pipeline : {edges_pipeline_, weights_pipeline_}) {
        if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(device, pipeline, nullptr);
    }
    for (const VkShaderModule module : {vertex_, fragment_}) {
        if (module != VK_NULL_HANDLE) vkDestroyShaderModule(device, module, nullptr);
    }
    if (pipeline_layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, pipeline_layout_, nullptr);
    if (set_layout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, set_layout_, nullptr);
    if (linear_ != VK_NULL_HANDLE) vkDestroySampler(device, linear_, nullptr);
}

Result<Smaa::Image> Smaa::MakeImage(VkExtent2D size, VkFormat format, VkImageUsageFlags usage) {
    Image out;
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {size.width, size.height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VmaAllocationInfo made{};
    if (const VkResult result = vmaCreateImage(device_.allocator(), &info, &allocation, &out.image, &out.memory, &made);
        result != VK_SUCCESS) {
        return VulkanFail("vmaCreateImage", result);
    }
    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = out.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (const VkResult result = vkCreateImageView(device_.device(), &view, nullptr, &out.view); result != VK_SUCCESS) {
        Destroy(out);
        return VulkanFail("vkCreateImageView", result);
    }
    bytes_ += made.size;
    return out;
}

void Smaa::Destroy(Image& image) {
    if (image.view != VK_NULL_HANDLE) vkDestroyImageView(device_.device(), image.view, nullptr);
    if (image.image != VK_NULL_HANDLE) vmaDestroyImage(device_.allocator(), image.image, image.memory);
    image = {};
}

Result<void> Smaa::LoadTables(VkCommandBuffer commands) {
    const VkImage images[] = {area_.image, search_.image};
    parts::ToGeneral(commands, images);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {kAreaSize.width, kAreaSize.height, 1};
    vkCmdCopyBufferToImage(commands, staging_, area_.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    copy.bufferOffset = sizeof kSmaaAreaTable;
    copy.imageExtent = {kSearchSize.width, kSearchSize.height, 1};
    vkCmdCopyBufferToImage(commands, staging_, search_.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    tables_loaded_ = true;
    return {};
}

Result<void> Smaa::Resize(VkCommandBuffer commands, VkExtent2D size) {
    // Buffers recorded earlier may still read these.
    Retired retired{{}, frame_};
    for (Image* image : {&edges_, &weights_, &mask_}) {
        if (image->image != VK_NULL_HANDLE) retired.images.push_back(std::exchange(*image, {}));
    }
    if (!retired.images.empty()) retired_.push_back(std::move(retired));
    size_ = {};
    bytes_ = table_bytes_;

    constexpr VkImageUsageFlags kWritten =
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    NIGHTCAP_TRY(edges, MakeImage(size, VK_FORMAT_R8G8_UNORM, kWritten));
    edges_ = edges;
    NIGHTCAP_TRY(weights, MakeImage(size, VK_FORMAT_R8G8B8A8_UNORM, kWritten));
    weights_ = weights;
    // One 32-bit word for 16 pixels: 32 words a tile, laid along a row.
    const VkExtent2D mask_size{
        parts::Groups(size.width, kTileWidth) * kTileWidth, parts::Groups(size.height, kTileHeight)};
    NIGHTCAP_TRY(mask,
                 MakeImage(mask_size, VK_FORMAT_R32_SINT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT));
    mask_ = mask;
    const VkImage images[] = {edges_.image, weights_.image, mask_.image};
    parts::ToGeneral(commands, images);

    const auto width = static_cast<float>(size.width);
    const auto height = static_cast<float>(size.height);
    const Params params{{width, height, 1.0F / width, 1.0F / height}, {0.07F, 32.0F, 16.0F, 25.0F}, {}, {}, {}};
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT);
    vkCmdUpdateBuffer(commands, params_, 0, sizeof params, &params);
    size_ = size;
    return {};
}

Result<void> Smaa::Record(VkCommandBuffer commands, VkImageView picture, VkImageLayout layout, VkExtent2D size) {
    set_ = VK_NULL_HANDLE;
    if (size.width == 0 || size.height == 0) return fail("SMAA needs a picture");
    if (!tables_loaded_) NIGHTCAP_TRY_VOID(LoadTables(commands));
    if (size.width != size_.width || size.height != size_.height) NIGHTCAP_TRY_VOID(Resize(commands, size));
    std::erase_if(retired_, [this](Retired& retired) {
        if (frame_ < retired.frame + kSlots) return false;
        for (Image& image : retired.images) Destroy(image);
        return true;
    });

    const VkDescriptorPool pool = pools_[frame_++ % kSlots];
    vkResetDescriptorPool(device_.device(), pool, 0);
    VkDescriptorSetAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = pool;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &set_layout_;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (const VkResult result = vkAllocateDescriptorSets(device_.device(), &allocate, &set); result != VK_SUCCESS) {
        return VulkanFail("vkAllocateDescriptorSets", result);
    }
    parts::Writes writes;
    writes.Buffer(set, 0, params_, 0, sizeof(Params))
        .Texture(set, 1, picture, layout)
        .Texture(set, 2, picture, layout)
        .Texture(set, 3, edges_.view)
        .Texture(set, 4, weights_.view)
        .Texture(set, 5, area_.view)
        .Texture(set, 6, search_.view)
        .Texture(set, 7, mask_.view)
        .Storage(set, 8, edges_.view)
        .Storage(set, 9, weights_.view)
        .Storage(set, 10, mask_.view)
        .Sampler(set, 11, linear_)
        .Sampler(set, 12, linear_)
        .Sampler(set, 13, linear_);
    writes.Send(device_.device());

    // The last frame's passes read what this one clears. The edge and weight
    // passes write only where there are edges.
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT);
    const VkClearColorValue zero{};
    const VkImageSubresourceRange whole{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    for (const VkImage image : {edges_.image, weights_.image}) {
        vkCmdClearColorImage(commands, image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &whole);
    }
    // The resolve reads the parameters too, which a resize has just written.
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);

    const std::uint32_t across = parts::Groups(size.width, kTileWidth);
    const std::uint32_t down = parts::Groups(size.height, kTileHeight);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout_, 0, 1, &set, 0, nullptr);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, edges_pipeline_);
    vkCmdDispatch(commands, across, down, 1);
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, weights_pipeline_);
    vkCmdDispatch(commands, across, down, 1);
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    set_ = set;
    return {};
}

Result<VkPipeline> Smaa::ResolveFor(const DrawTarget& target) {
    for (const Pipeline& made : resolves_) {
        if (made.target == target) return made.pipeline;
    }
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex_;
    stages[0].pName = "main";
    stages[1] = stages[0];
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment_;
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
    multisample.rasterizationSamples = target.samples;
    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    std::array<VkPipelineColorBlendAttachmentState, 8> blend{};
    blend[0].colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blending{};
    blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blending.attachmentCount = target.color_count;
    blending.pAttachments = blend.data();
    const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamic_states;
    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = target.color_count;
    rendering.pColorAttachmentFormats = target.colors.data();
    rendering.depthAttachmentFormat = target.depth;
    rendering.stencilAttachmentFormat = target.stencil;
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
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blending;
    info.pDynamicState = &dynamic;
    info.layout = pipeline_layout_;
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (const VkResult result =
            vkCreateGraphicsPipelines(device_.device(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
        result != VK_SUCCESS) {
        return VulkanFail("vkCreateGraphicsPipelines", result);
    }
    resolves_.push_back({target, pipeline});
    return pipeline;
}

Result<void> Smaa::Draw(VkCommandBuffer commands, const DrawTarget& target) {
    if (set_ == VK_NULL_HANDLE) return fail("SMAA has nothing to draw yet");
    if (target.color_count == 0) return fail("SMAA draws into a colour target");
    NIGHTCAP_TRY(pipeline, ResolveFor(target));
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1, &set_, 0, nullptr);
    // The resolve reads by pixel position, so the viewport is not flipped.
    const VkViewport viewport{0.0F, 0.0F, static_cast<float>(size_.width), static_cast<float>(size_.height),
                              0.0F, 1.0F};
    const VkRect2D scissor{{0, 0}, size_};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &scissor);
    vkCmdDraw(commands, 3, 1, 0, 0);
    return {};
}

}  // namespace nightcap::upscale
