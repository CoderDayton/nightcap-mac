// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/character_motion.h"

#include <cstring>
#include <utility>

#include "shaders.inc"
#include "vulkan_parts.h"

namespace nightcap::upscale {

using graphics::VulkanFail;

namespace {

constexpr VkFormat kFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkShaderStageFlags kStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
constexpr parts::Binding kBindings[] = {
    {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER}};
constexpr VkDescriptorPoolSize kPoolSizes[] = {
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}};
// The most a device may ask storage buffer offsets to be aligned to.
constexpr VkDeviceSize kAlignment = 256;
constexpr VkDeviceSize kRowBytes = CharacterMotion::kRows * sizeof(CharacterMotion::Row);
constexpr VkDeviceSize kSlotBytes = (kRowBytes + kAlignment - 1) / kAlignment * kAlignment;

struct Push {
    std::uint32_t now;
    std::uint32_t before;
    std::uint32_t table;
    std::uint32_t cameras;
};

// Keep at or above the slack in character_motion.frag, whose z / 1000 is up to
// 16777 of a float's steps, or the test drops pixels the shader would keep.
constexpr float kBiasSteps = 20000.0F;
constexpr float kBiasSlope = 2.0F;

bool HasStencil(VkFormat format) {
    return format == VK_FORMAT_D32_SFLOAT_S8_UINT || format == VK_FORMAT_D24_UNORM_S8_UINT ||
           format == VK_FORMAT_D16_UNORM_S8_UINT;
}

void Move(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 after,
          VkPipelineStageFlags2 until, VkAccessFlags2 wrote, VkAccessFlags2 next,
          VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT) {
    VkImageMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.srcStageMask = after;
    barrier.srcAccessMask = wrote;
    barrier.dstStageMask = until;
    barrier.dstAccessMask = next;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {aspect, 0, 1, 0, 1};
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
}

}  // namespace

Result<std::unique_ptr<CharacterMotion>> CharacterMotion::Create(const graphics::VulkanDevice& device,
                                                                 std::mutex& queue_lock) {
    std::unique_ptr<CharacterMotion> made(new CharacterMotion(device, queue_lock));
    NIGHTCAP_TRY_VOID(made->Init());
    return made;
}

Result<void> CharacterMotion::Init() {
    const VkDevice device = device_.device();
    NIGHTCAP_TRY_VOID(InitHost(kPoolSizes, 1, kSlotBytes, HostMemory::kReadBack));
    NIGHTCAP_TRY(set_layout, parts::SetLayout(device, kBindings, kStages));
    set_layout_ = set_layout;
    NIGHTCAP_TRY(pipeline_layout, parts::PipelineLayout(device, set_layout_, sizeof(Push), VK_SHADER_STAGE_VERTEX_BIT));
    pipeline_layout_ = pipeline_layout;
    NIGHTCAP_TRY(rigid, parts::Module(device, kCharacterMotionRigidVertex));
    vertex_[0] = rigid;
    NIGHTCAP_TRY(weighted, parts::Module(device, kCharacterMotionWeightedVertex));
    vertex_[1] = weighted;
    NIGHTCAP_TRY(single, parts::Module(device, kCharacterMotionFragment));
    fragment_[0] = single;
    NIGHTCAP_TRY(multisampled, parts::Module(device, kCharacterMotionFragmentMultisampled));
    fragment_[1] = multisampled;
    return {};
}

CharacterMotion::~CharacterMotion() {
    const VkDevice device = device_.device();
    WaitIdle();
    Destroy(motion_);
    FreeRetired(true);
    for (const Pipeline& made : pipelines_) vkDestroyPipeline(device, made.pipeline, nullptr);
    for (const VkShaderModule module : {vertex_[0], vertex_[1], fragment_[0], fragment_[1]}) {
        if (module != VK_NULL_HANDLE) vkDestroyShaderModule(device, module, nullptr);
    }
    if (pipeline_layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, pipeline_layout_, nullptr);
    if (set_layout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, set_layout_, nullptr);
}

CharacterMotion::Rows CharacterMotion::Begin() {
    slot_ = NextSlot();
    FreeRetired(false);
    const auto first = static_cast<std::uint32_t>(slot_.offset / sizeof(Row));
    return {static_cast<Row*>(slot_.mapped) - first, first};
}

Result<VkPipeline> CharacterMotion::PipelineFor(const CharacterMesh& mesh, bool multisampled, VkFormat depth) {
    Pipeline wanted;
    wanted.weighted = mesh.weighted;
    wanted.multisampled = multisampled;
    wanted.depth = depth;
    const std::uint32_t streams = mesh.weighted ? 3 : 2;
    for (std::uint32_t i = 0; i < streams; ++i) wanted.formats[i] = mesh.streams[i].format;
    for (const Pipeline& made : pipelines_) {
        if (made == wanted) return made.pipeline;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex_[mesh.weighted ? 1 : 0];
    stages[0].pName = "main";
    stages[1] = stages[0];
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment_[multisampled ? 1 : 0];
    VkVertexInputBindingDescription bindings[3]{};
    VkVertexInputAttributeDescription attributes[3]{};
    for (std::uint32_t i = 0; i < streams; ++i) {
        bindings[i] = {i, 0, VK_VERTEX_INPUT_RATE_VERTEX};
        attributes[i] = {i, i, wanted.formats[i], 0};
    }
    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = streams;
    vertex_input.pVertexBindingDescriptions = bindings;
    vertex_input.vertexAttributeDescriptionCount = streams;
    vertex_input.pVertexAttributeDescriptions = attributes;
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
    raster.lineWidth = 1.0F;
    raster.depthBiasEnable = VK_TRUE;
    raster.depthBiasConstantFactor = kBiasSteps;
    raster.depthBiasSlopeFactor = kBiasSlope;
    VkPipelineDepthStencilStateCreateInfo test{};
    test.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    test.depthTestEnable = depth != VK_FORMAT_UNDEFINED ? VK_TRUE : VK_FALSE;
    test.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blending{};
    blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blending.attachmentCount = 1;
    blending.pAttachments = &blend;
    const VkDynamicState dynamic_states[] = {
        VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE,
        VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(std::size(dynamic_states));
    dynamic.pDynamicStates = dynamic_states;
    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &kFormat;
    rendering.depthAttachmentFormat = depth;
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
    info.pDepthStencilState = &test;
    info.pColorBlendState = &blending;
    info.pDynamicState = &dynamic;
    info.layout = pipeline_layout_;
    if (const VkResult result =
            vkCreateGraphicsPipelines(device_.device(), VK_NULL_HANDLE, 1, &info, nullptr, &wanted.pipeline);
        result != VK_SUCCESS) {
        return VulkanFail("vkCreateGraphicsPipelines", result);
    }
    pipelines_.push_back(wanted);
    return wanted.pipeline;
}

Result<void> CharacterMotion::Record(VkCommandBuffer commands, std::span<const CharacterMesh> meshes, const Matrix& now,
                                     const Matrix& before, SceneInputs& inputs) {
    const bool multisampled = inputs.depth_samples > 1;
    const bool tested = !multisampled && inputs.depth_image != VK_NULL_HANDLE;
    std::vector<VkPipeline> made;
    made.reserve(meshes.size());
    for (const CharacterMesh& mesh : meshes) {
        NIGHTCAP_TRY(pipeline, PipelineFor(mesh, multisampled, tested ? inputs.depth_format : VK_FORMAT_UNDEFINED));
        made.push_back(pipeline);
    }
    const VkExtent2D size = inputs.render;
    if (size.width != size_.width || size.height != size_.height) {
        if (motion_.image != VK_NULL_HANDLE) Retire({std::exchange(motion_, {})});
        size_ = {};
        NIGHTCAP_TRY(image, MakeImage(size, kFormat,
                                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                          VK_IMAGE_USAGE_TRANSFER_SRC_BIT));
        motion_ = image;
        size_ = size;
    }
    std::memcpy(slot_.mapped, now.data(), sizeof now);
    std::memcpy(static_cast<std::byte*>(slot_.mapped) + sizeof now, before.data(), sizeof before);
    NIGHTCAP_TRY(set, Allocate(slot_.pool, set_layout_));
    parts::Writes writes;
    writes.Buffer(set, 0, params(), 0, kSlots * kSlotBytes, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
        .Sampled(set, 1, nearest(), inputs.depth,
                 tested ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : inputs.depth_layout);
    writes.Send(device_.device());

    // Cleared below, so what last frame's passes read may go.
    Move(commands, motion_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
         VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE,
         VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    constexpr VkPipelineStageFlags2 kReaders =
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    constexpr VkPipelineStageFlags2 kTests =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
    if (HasStencil(inputs.depth_format)) aspect |= VK_IMAGE_ASPECT_STENCIL_BIT;
    if (tested) {
        Move(commands, inputs.depth_image, inputs.depth_layout, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
             kReaders, kTests | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE,
             VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, aspect);
    }
    VkRenderingAttachmentInfo scene{};
    scene.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    scene.imageView = inputs.depth;
    scene.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    scene.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    scene.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
    VkRenderingAttachmentInfo color{};
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageView = motion_.view;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = {{0, 0}, size};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color;
    if (tested) rendering.pDepthAttachment = &scene;
    vkCmdBeginRendering(commands, &rendering);
    // The client's viewport: Metal's clip space points up, and the jitter moves the image.
    const VkViewport viewport{
        inputs.camera.jitter[0],
        static_cast<float>(size.height) + inputs.camera.jitter[1],
        static_cast<float>(size.width),
        -static_cast<float>(size.height),
        0.0F,
        1.0F};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &rendering.renderArea);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1, &set, 0, nullptr);
    VkPipeline bound = VK_NULL_HANDLE;
    for (std::size_t i = 0; i < meshes.size(); ++i) {
        const CharacterMesh& mesh = meshes[i];
        if (made[i] != bound) {
            bound = made[i];
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, bound);
        }
        VkBuffer buffers[3];
        VkDeviceSize offsets[3];
        VkDeviceSize strides[3];
        const std::uint32_t streams = mesh.weighted ? 3 : 2;
        for (std::uint32_t s = 0; s < streams; ++s) {
            buffers[s] = mesh.streams[s].buffer;
            offsets[s] = mesh.streams[s].offset;
            strides[s] = mesh.streams[s].stride;
        }
        vkCmdBindVertexBuffers2(commands, 0, streams, buffers, offsets, nullptr, strides);
        vkCmdBindIndexBuffer(commands, mesh.indices, mesh.index_offset, mesh.index_type);
        vkCmdSetCullMode(commands, mesh.cull);
        vkCmdSetFrontFace(commands, mesh.front);
        const Push push{mesh.now, mesh.before, mesh.table, static_cast<std::uint32_t>(slot_.offset / sizeof(Row))};
        vkCmdPushConstants(commands, pipeline_layout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof push, &push);
        vkCmdDrawIndexed(commands, mesh.index_count, 1, 0, mesh.base_vertex, 0);
    }
    vkCmdEndRendering(commands);
    if (tested) {
        Move(commands, inputs.depth_image, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, inputs.depth_layout,
             kTests | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, kReaders, VK_ACCESS_2_NONE,
             VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, aspect);
    }
    Move(commands, motion_.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    inputs.own_motion = motion_.view;
    inputs.own_motion_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    return {};
}

}  // namespace nightcap::upscale
