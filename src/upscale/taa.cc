// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/taa.h"

#include <cstring>

#include "shaders.inc"
#include "vulkan_parts.h"

namespace nightcap::upscale {

namespace {

constexpr VkDescriptorType kSampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
constexpr VkDescriptorType kStorage = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;

constexpr parts::Binding kBindings[] = {{0, kSampled}, {1, kSampled}, {2, kSampled}, {3, kSampled}, {4, kSampled},
                                        {5, kStorage}, {6, kStorage}, {7, kStorage}, {8, kSampled}, {9, kSampled}};
constexpr VkDescriptorPoolSize kPoolSizes[] = {{kSampled, 7}, {kStorage, 3}};

// Tuned with upscale-bench --quality: long history where nothing moves, short
// where it does, so moving edges don't smear.
constexpr float kFramesStill = 32.0F;
constexpr float kFramesMoving = 6.0F;

// taa.comp's push constants.
struct Push {
    float clip_to_previous[16];
    std::uint32_t size[2];
    float jitter[2];
    float previous_jitter[2];
    std::uint32_t reset;
    std::uint32_t has_opaque;
    float frames_still;
    float frames_moving;
    std::uint32_t scene_depth;
    std::uint32_t has_own_motion;
};
static_assert(sizeof(Push) == 112);

}  // namespace

Result<std::unique_ptr<Taa>> Taa::Create(const graphics::VulkanDevice& device, std::mutex& queue_lock) {
    std::unique_ptr<Taa> out(new Taa(device, queue_lock));
    NIGHTCAP_TRY_VOID(out->Init());
    return out;
}

Result<void> Taa::Init() {
    NIGHTCAP_TRY_VOID(Upscaler::Init(kPoolSizes, 1));
    const VkDevice device = device_.device();
    NIGHTCAP_TRY(set, parts::SetLayout(device, kBindings, VK_SHADER_STAGE_COMPUTE_BIT));
    set_layout_ = set;
    NIGHTCAP_TRY(layout, parts::PipelineLayout(device, set_layout_, sizeof(Push), VK_SHADER_STAGE_COMPUTE_BIT));
    pipeline_layout_ = layout;
    NIGHTCAP_TRY(pipeline, parts::Compute(device, pipeline_layout_, kTaa));
    pipeline_ = pipeline;
    return {};
}

Taa::~Taa() {
    const VkDevice device = device_.device();
    WaitIdle();
    for (Image* image : Images()) Destroy(*image);
    if (pipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device, pipeline_, nullptr);
    if (pipeline_layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, pipeline_layout_, nullptr);
    if (set_layout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, set_layout_, nullptr);
}

std::vector<Upscaler::Image*> Taa::Images() { return {&history_[0], &history_[1], &luma_[0], &luma_[1]}; }

Result<void> Taa::MakeImages(VkExtent2D render, VkExtent2D display) {
    if (render.width != display.width || render.height != display.height) {
        return fail("TAA needs the scene at the display's size");
    }
    constexpr VkImageUsageFlags kCleared = kReadWrite | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    for (Image& image : history_) {
        NIGHTCAP_TRY(made, MakeImage(display, VK_FORMAT_R16G16B16A16_SFLOAT, kCleared));
        image = made;
    }
    for (Image& image : luma_) {
        NIGHTCAP_TRY(made, MakeImage(render, VK_FORMAT_R16_SFLOAT, kCleared));
        image = made;
    }
    return {};
}

void Taa::Prepare(VkCommandBuffer commands) {
    const VkClearColorValue zero{};
    const VkImageSubresourceRange whole{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    for (const Image* image : {&history_[0], &history_[1], &luma_[0], &luma_[1]}) {
        vkCmdClearColorImage(commands, image->image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &whole);
    }
    at_ = 0;
}

Result<void> Taa::RecordPasses(VkCommandBuffer commands, const SceneInputs& inputs, const Frame& frame) {
    NIGHTCAP_TRY(set, Allocate(frame.pool, set_layout_));
    const std::uint32_t before = at_ ^ 1U;
    const bool opaque = inputs.opaque != VK_NULL_HANDLE;
    const bool own_motion = inputs.own_motion != VK_NULL_HANDLE;
    const bool scene_depth = ConvertsDepth(inputs);
    parts::Writes writes;
    writes.Sampled(set, 0, nearest(), inputs.color, inputs.color_layout)
        .Sampled(set, 1, nearest(), scene_depth ? inputs.depth : frame.depth,
                 scene_depth ? inputs.depth_layout : VK_IMAGE_LAYOUT_GENERAL)
        .Sampled(set, 2, nearest(), frame.previous_depth, VK_IMAGE_LAYOUT_GENERAL)
        .Sampled(set, 3, linear(), history_[before].view, VK_IMAGE_LAYOUT_GENERAL)
        .Sampled(set, 4, linear(), luma_[before].view, VK_IMAGE_LAYOUT_GENERAL)
        .Storage(set, 5, history_[at_].view)
        .Storage(set, 6, frame.depth)
        .Storage(set, 7, luma_[at_].view)
        .Sampled(set, 8, nearest(), opaque ? inputs.opaque : inputs.color,
                 opaque ? inputs.opaque_layout : inputs.color_layout)
        .Sampled(set, 9, nearest(), own_motion ? inputs.own_motion : inputs.color,
                 own_motion ? inputs.own_motion_layout : inputs.color_layout);
    writes.Send(device_.device());

    Push push{};
    std::memcpy(push.clip_to_previous, inputs.camera.clip_to_previous_columns.data(), sizeof push.clip_to_previous);
    push.size[0] = inputs.render.width;
    push.size[1] = inputs.render.height;
    push.jitter[0] = inputs.camera.jitter[0];
    push.jitter[1] = inputs.camera.jitter[1];
    push.previous_jitter[0] = previous_jitter_[0];
    push.previous_jitter[1] = previous_jitter_[1];
    push.reset = frame.reset ? 1 : 0;
    push.has_opaque = opaque ? 1 : 0;
    push.frames_still = kFramesStill;
    push.frames_moving = kFramesMoving;
    push.scene_depth = scene_depth ? 1 : 0;
    push.has_own_motion = own_motion ? 1 : 0;
    previous_jitter_ = inputs.camera.jitter;

    if (inputs.step) inputs.step("resolve");
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout_, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(commands, pipeline_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
    vkCmdDispatch(commands, parts::Groups(inputs.render.width), parts::Groups(inputs.render.height), 1);
    at_ = before;
    return {};
}

}  // namespace nightcap::upscale
