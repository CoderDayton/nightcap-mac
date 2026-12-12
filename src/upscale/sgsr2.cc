// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/sgsr2.h"

#include <vk_mem_alloc.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "shaders.inc"
#include "vulkan_parts.h"

namespace nightcap::upscale {

using graphics::VulkanFail;

namespace {

// SGSR 2's Params block, std140.
struct Params {
    std::uint32_t render[2];
    std::uint32_t display[2];
    float render_reciprocal[2];
    float display_reciprocal[2];
    float jitter[2];
    // 1 when SceneInputs::opaque is set, for the reactive mask.
    float has_opaque;
    float padding;
    float clip_to_previous[16];
    float pre_exposure;
    float tan_half_fov_x;
    float near;
    float min_lerp;
    std::uint32_t same_camera;
    std::uint32_t reset;
    // Last frame's jitter, as `jitter`.
    float previous_jitter[2];
};
static_assert(sizeof(Params) == 144);

// Under a still camera, the part of its weight history keeps where its colour
// left the neighbourhood box and was clamped back into it; moving, none.
// The colour itself is always clamped: SGSR 2's sample kept this part of it
// outside the box, which trailed whatever animates in place.
constexpr float kStillLerp = 0.3F;

constexpr parts::Binding kPassBindings[] = {
    {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER},         {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER},
    {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER}, {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER},
    {4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},          {5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},
    {6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER},         {7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER},
    {8, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},          {9, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER},
    {10, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER}};

// The convert and upscale passes' two sets.
constexpr VkDescriptorPoolSize kPoolSizes[] = {
    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2},
    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 12},
    {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 6},
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2}};

// SGSR 2's Measured block: still then moving pixels, each a count and two
// sums of luma error in 1/256; then reactive pixels, all pixels, and pixels
// whose history was dropped, on the camera-held motion, and dropped for colour.
constexpr std::size_t kMeasured = 11;

bool Measuring() {
    static const bool on = std::getenv("NIGHTCAP_SGSR2_MEASURE") != nullptr;
    return on;
}

}  // namespace

Result<std::unique_ptr<Sgsr2>> Sgsr2::Create(const graphics::VulkanDevice& device, std::mutex& queue_lock) {
    std::unique_ptr<Sgsr2> out(new Sgsr2(device, queue_lock));
    NIGHTCAP_TRY_VOID(out->Init());
    return out;
}

Result<void> Sgsr2::Init() {
    NIGHTCAP_TRY_VOID(Upscaler::Init(kPoolSizes, 2));
    const VkDevice device = device_.device();
    NIGHTCAP_TRY(pass_layout, parts::SetLayout(device, kPassBindings, VK_SHADER_STAGE_COMPUTE_BIT));
    pass_layout_ = pass_layout;
    NIGHTCAP_TRY(pass_pipeline_layout, parts::PipelineLayout(device, pass_layout_, 0, 0));
    pass_pipeline_layout_ = pass_pipeline_layout;
    NIGHTCAP_TRY(convert, parts::Compute(device, pass_pipeline_layout_, kSgsr2Convert));
    convert_ = convert;
    const VkBool32 measure = Measuring() ? VK_TRUE : VK_FALSE;
    const VkSpecializationMapEntry measure_entry{0, 0, sizeof measure};
    const VkSpecializationInfo specialization{1, &measure_entry, sizeof measure, &measure};
    NIGHTCAP_TRY(upscale, parts::Compute(device, pass_pipeline_layout_, kSgsr2Upscale, &specialization));
    upscale_ = upscale;

    VkBufferCreateInfo buffer{};
    buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer.size = kSlots * kSlotBytes;
    buffer.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VmaAllocationCreateInfo host{};
    host.usage = VMA_MEMORY_USAGE_AUTO;
    host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    host.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VmaAllocationInfo mapped{};
    if (const VkResult result =
            vmaCreateBuffer(device_.allocator(), &buffer, &host, &measured_, &measured_memory_, &mapped);
        result != VK_SUCCESS) {
        return VulkanFail("vmaCreateBuffer", result);
    }
    measured_mapped_ = mapped.pMappedData;
    std::memset(measured_mapped_, 0, kSlots * kSlotBytes);
    return {};
}

Sgsr2::~Sgsr2() {
    const VkDevice device = device_.device();
    WaitIdle();
    for (Image* image : Images()) Destroy(*image);
    if (measured_ != VK_NULL_HANDLE) vmaDestroyBuffer(device_.allocator(), measured_, measured_memory_);
    for (const VkPipeline pipeline : {convert_, upscale_}) {
        if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(device, pipeline, nullptr);
    }
    if (pass_pipeline_layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, pass_pipeline_layout_, nullptr);
    if (pass_layout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, pass_layout_, nullptr);
}

std::vector<Upscaler::Image*> Sgsr2::Images() {
    return {&velocity_, &motion_, &luma_[0], &luma_[1], &reactive_, &history_[0], &history_[1]};
}

Result<void> Sgsr2::MakeImages(VkExtent2D render, VkExtent2D display) {
    NIGHTCAP_TRY(velocity,
                 MakeImage(render, VK_FORMAT_R8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
    velocity_ = velocity;
    NIGHTCAP_TRY(motion, MakeImage(render, VK_FORMAT_R16G16B16A16_SFLOAT, kReadWrite));
    motion_ = motion;
    for (Image& luma : luma_) {
        NIGHTCAP_TRY(made, MakeImage(render, VK_FORMAT_R32_UINT, kReadWrite));
        luma = made;
    }
    // The reactive mask and the previous-depth check's mismatch.
    NIGHTCAP_TRY(reactive, MakeImage(render, VK_FORMAT_R16G16B16A16_SFLOAT, kReadWrite));
    reactive_ = reactive;
    for (Image& history : history_) {
        NIGHTCAP_TRY(made,
                     MakeImage(display, VK_FORMAT_R16G16B16A16_SFLOAT, kReadWrite | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
        history = made;
    }
    return {};
}

void Sgsr2::Prepare(VkCommandBuffer commands) {
    // No motion vectors from the client: a zero velocity makes SGSR 2 reproject
    // depth. History's w carries over every frame, so it must start at 0, not
    // garbage.
    const VkClearColorValue zero{};
    const VkImageSubresourceRange whole{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    for (const VkImage image : {velocity_.image, history_[0].image, history_[1].image}) {
        vkCmdClearColorImage(commands, image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &whole);
    }
}

Result<void> Sgsr2::RecordPasses(VkCommandBuffer commands, const SceneInputs& inputs, const Frame& frame) {
    NIGHTCAP_TRY(convert_set, Allocate(frame.pool, pass_layout_));
    NIGHTCAP_TRY(upscale_set, Allocate(frame.pool, pass_layout_));
    const VkExtent2D render = inputs.render;
    const VkExtent2D display = inputs.display;

    Params params{};
    params.render[0] = render.width;
    params.render[1] = render.height;
    params.display[0] = display.width;
    params.display[1] = display.height;
    params.render_reciprocal[0] = 1.0F / static_cast<float>(render.width);
    params.render_reciprocal[1] = 1.0F / static_cast<float>(render.height);
    params.display_reciprocal[0] = 1.0F / static_cast<float>(display.width);
    params.display_reciprocal[1] = 1.0F / static_cast<float>(display.height);
    std::memcpy(params.clip_to_previous, inputs.camera.clip_to_previous_columns.data(), sizeof params.clip_to_previous);
    params.jitter[0] = inputs.camera.jitter[0];
    params.jitter[1] = inputs.camera.jitter[1];
    const bool opaque = inputs.opaque != VK_NULL_HANDLE;
    params.has_opaque = opaque ? 1.0F : 0.0F;
    params.pre_exposure = 1.0F;
    params.tan_half_fov_x = inputs.camera.tan_half_fov_x;
    params.near = 0.1F;
    // Read by the shader only to pick 9 neighbours over 5; a moving camera on
    // desktop GPUs can afford the 9, for a better upscale and history clamp.
    params.same_camera = 1;
    params.min_lerp = inputs.camera.same_camera ? kStillLerp : 0.0F;
    params.reset = frame.reset ? 1 : 0;
    params.previous_jitter[0] = previous_jitter_[0];
    params.previous_jitter[1] = previous_jitter_[1];
    previous_jitter_ = inputs.camera.jitter;
    std::memcpy(frame.mapped, &params, sizeof params);
    if (Measuring()) Measure(frame.slot);

    const Image& previous = history_[history_at_];
    const Image& next = history_[history_at_ ^ 1];
    const VkSampler nearest = Upscaler::nearest();
    const VkSampler linear = Upscaler::linear();
    parts::Writes writes;
    writes.Buffer(convert_set, 0, Upscaler::params(), frame.offset, sizeof params)
        .Sampled(convert_set, 1, nearest, inputs.color, inputs.color_layout)
        .Sampled(convert_set, 2, nearest, frame.depth, VK_IMAGE_LAYOUT_GENERAL)
        .Sampled(convert_set, 9, nearest, frame.previous_depth, VK_IMAGE_LAYOUT_GENERAL)
        .Sampled(convert_set, 10, nearest, luma_[luma_at_ ^ 1].view, VK_IMAGE_LAYOUT_GENERAL)
        .Sampled(convert_set, 3, nearest, velocity_.view, VK_IMAGE_LAYOUT_GENERAL)
        .Storage(convert_set, 4, motion_.view)
        .Storage(convert_set, 5, luma_[luma_at_].view)
        // Without a solid-only image the shader reads none; the scene stands in.
        .Sampled(convert_set, 7, nearest, opaque ? inputs.opaque : inputs.color,
                 opaque ? inputs.opaque_layout : inputs.color_layout)
        .Storage(convert_set, 8, reactive_.view);
    writes.Buffer(upscale_set, 0, Upscaler::params(), frame.offset, sizeof params)
        .Sampled(upscale_set, 1, linear, previous.view, VK_IMAGE_LAYOUT_GENERAL)
        .Sampled(upscale_set, 2, linear, motion_.view, VK_IMAGE_LAYOUT_GENERAL)
        .Sampled(upscale_set, 3, nearest, luma_[luma_at_].view, VK_IMAGE_LAYOUT_GENERAL)
        .Storage(upscale_set, 4, output().view)
        .Storage(upscale_set, 5, next.view)
        .Buffer(upscale_set, 6, measured_, frame.offset, kMeasured * sizeof(std::uint32_t),
                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
        .Sampled(upscale_set, 7, linear, reactive_.view, VK_IMAGE_LAYOUT_GENERAL);
    writes.Send(device_.device());

    if (inputs.step) inputs.step("convert");
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, convert_);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pass_pipeline_layout_, 0, 1, &convert_set, 0,
                            nullptr);
    vkCmdDispatch(commands, parts::Groups(render.width), parts::Groups(render.height), 1);
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);

    if (inputs.step) inputs.step("upscale");
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, upscale_);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pass_pipeline_layout_, 0, 1, &upscale_set, 0,
                            nullptr);
    vkCmdDispatch(commands, parts::Groups(display.width), parts::Groups(display.height), 1);

    history_at_ ^= 1;
    luma_at_ ^= 1;
    return {};
}

// The slot's sums are from kSlots frames ago, which the GPU has finished.
void Sgsr2::Measure(std::size_t slot) {
    auto* const sums = reinterpret_cast<std::uint32_t*>(static_cast<char*>(measured_mapped_) + slot * kSlotBytes);
    for (std::size_t i = 0; i < kMeasured; ++i) measured_sums_[i] += sums[i];
    std::memset(sums, 0, kMeasured * sizeof(std::uint32_t));
    if (frame() % 240 != 0) return;
    const auto& s = measured_sums_;
    const auto error = [](std::uint64_t sum, std::uint64_t count) {
        return count == 0 ? 0.0 : static_cast<double>(sum) / static_cast<double>(count) / 256.0;
    };
    const std::uint64_t all = s[0] + s[3];
    std::fprintf(stderr,
                 "[upscale] SGSR 2 history vs this frame, mean luma error: "
                 "moving pixels (%.0f%%) %.4f with motion "
                 "vectors, %.4f without; still pixels %.4f with, %.4f without\n",
                 all == 0 ? 0.0 : 100.0 * static_cast<double>(s[3]) / static_cast<double>(all), error(s[4], s[3]),
                 error(s[5], s[3]), error(s[1], s[0]), error(s[2], s[0]));
    const auto share = [&s](std::uint64_t count) {
        return s[7] == 0 ? 0.0 : 100.0 * static_cast<double>(count) / static_cast<double>(s[7]);
    };
    std::fprintf(stderr,
                 "[upscale] SGSR 2 reactive mask: %.2f%% of pixels; history dropped: %.2f%% (for colour %.2f%%); "
                 "camera-held motion: %.2f%%\n",
                 share(s[6]), share(s[8]), share(s[10]), share(s[9]));
    measured_sums_ = {};
}

}  // namespace nightcap::upscale
