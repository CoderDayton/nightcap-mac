// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/fsr3.h"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cstring>
#include <span>

#include "shaders.inc"
#include "vulkan_parts.h"

namespace nightcap::upscale {

namespace {

constexpr VkDescriptorType kTexture = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
constexpr VkDescriptorType kStorage = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
constexpr VkDescriptorType kBuffer = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
constexpr VkDescriptorType kCombined = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
// FidelityFX's GLSL takes its linear clamp sampler here.
constexpr std::uint32_t kLinearBinding = 1001;
constexpr parts::Binding kLinear{kLinearBinding, VK_DESCRIPTOR_TYPE_SAMPLER};

// Each pass's bindings, as its SPIR-V declares them.
constexpr parts::Binding kInputsBindings[] = {{0, kCombined}, {1, kCombined}, {2, kCombined}, {3, kStorage},
                                              {4, kStorage},  {5, kCombined}, {6, kCombined}, {7, kStorage}};
constexpr parts::Binding kPrepareInputsBindings[] = {{0, kTexture}, {1, kTexture}, {2, kTexture},
                                                     {3, kStorage}, {4, kStorage}, {5, kStorage},
                                                     {6, kStorage}, {7, kStorage}, {8, kBuffer}};
constexpr parts::Binding kLumaPyramidBindings[] = {
    {0, kTexture}, {1, kTexture}, {2, kStorage}, {3, kStorage},  {4, kStorage}, {5, kStorage}, {6, kStorage},
    {7, kStorage}, {8, kStorage}, {9, kStorage}, {10, kStorage}, {11, kBuffer}, {12, kBuffer}};
constexpr parts::Binding kShadingChangePyramidBindings[] = {
    {0, kTexture}, {1, kTexture}, {2, kTexture}, {3, kTexture},  {4, kStorage}, {5, kStorage}, {6, kStorage},
    {7, kStorage}, {8, kStorage}, {9, kStorage}, {10, kStorage}, {11, kBuffer}, {12, kBuffer}};
constexpr parts::Binding kShadingChangeBindings[] = {{0, kTexture}, {1, kStorage}, {2, kBuffer}, kLinear};
constexpr parts::Binding kPrepareReactivityBindings[] = {
    {0, kTexture}, {1, kTexture}, {2, kTexture}, {3, kTexture},  {4, kTexture},  {5, kTexture}, {6, kTexture},
    {7, kTexture}, {8, kTexture}, {9, kStorage}, {10, kStorage}, {11, kStorage}, {12, kBuffer}, kLinear};
constexpr parts::Binding kLumaInstabilityBindings[] = {{0, kTexture}, {1, kTexture}, {2, kTexture}, {3, kTexture},
                                                       {4, kTexture}, {5, kTexture}, {6, kTexture}, {7, kStorage},
                                                       {8, kStorage}, {9, kBuffer},  kLinear};
// Binding 4, the Lanczos table, is compiled out.
constexpr parts::Binding kAccumulateBindings[] = {
    {0, kTexture}, {1, kTexture}, {2, kTexture},  {3, kTexture},  {5, kTexture}, {6, kTexture}, {7, kTexture},
    {8, kTexture}, {9, kStorage}, {10, kStorage}, {11, kStorage}, {12, kBuffer}, kLinear};

// One frame's eight sets.
constexpr VkDescriptorPoolSize kPoolSizes[] = {
    {kCombined, 5}, {kTexture, 40}, {kStorage, 36}, {kBuffer, 10}, {VK_DESCRIPTOR_TYPE_SAMPLER, 4}};

// cbFSR3Upscaler, std140.
struct Constants {
    std::int32_t render[2];
    std::int32_t previous_render[2];
    std::int32_t upscale[2];
    std::int32_t previous_upscale[2];
    std::int32_t max_render[2];
    std::int32_t max_upscale[2];
    float device_to_view_depth[4];
    float jitter[2];
    float previous_jitter[2];
    float motion_vector_scale[2];
    float downscale[2];
    float motion_vector_jitter_cancellation[2];
    float tan_half_fov;
    float jitter_sequence_length;
    float delta_time;
    float delta_pre_exposure;
    float view_space_to_meters;
    float frame_index;
    float velocity_factor;
    float reactiveness_scale;
    float shading_change_scale;
    float accumulation_added_per_frame;
    float min_disocclusion_accumulation;
};
static_assert(sizeof(Constants) == 148);

struct SpdConstants {
    std::uint32_t mips;
    std::uint32_t work_groups;
    std::uint32_t work_group_offset[2];
    std::uint32_t render[2];
};

struct InputsPush {
    float clip_to_previous[16];
    std::uint32_t render[2];
    std::uint32_t has_opaque;
    std::uint32_t reset;
    float jitter[2];
    float previous_jitter[2];
};
static_assert(sizeof(InputsPush) == 96);

// The SPD constants sit apart from the main block, at the largest offset
// alignment Vulkan allows.
constexpr VkDeviceSize kSpdAt = 256;
// The client's near plane, as SGSR 2 takes it too.
constexpr float kNear = 0.1F;
constexpr float kStudsToMeters = 0.28F;

constexpr VkImageSubresourceRange kWhole{VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1};

void Clear(VkCommandBuffer commands, VkImage image, const VkClearColorValue& value) {
    vkCmdClearColorImage(commands, image, VK_IMAGE_LAYOUT_GENERAL, &value, 1, &kWhole);
}

VkExtent2D Half(VkExtent2D size) { return {std::max(1U, size.width / 2), std::max(1U, size.height / 2)}; }

// The passes' names in a timed trace, in the order they run.
constexpr const char* kStepNames[] = {"inputs",         "prepare inputs",     "luma pyramid",     "shading pyramid",
                                      "shading change", "prepare reactivity", "luma instability", "accumulate"};

}  // namespace

const char* Fsr3::Unsupported(const graphics::VulkanDevice& device) {
    if (!device.features().shaderStorageImageExtendedFormats) {
        return "FSR 3.1 needs storage images in 8- and 16-bit formats";
    }
    // Its two pyramid passes reduce with subgroup quad operations.
    VkPhysicalDeviceSubgroupProperties subgroup{};
    subgroup.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
    VkPhysicalDeviceProperties2 properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties.pNext = &subgroup;
    vkGetPhysicalDeviceProperties2(device.physical_device(), &properties);
    if ((subgroup.supportedOperations & VK_SUBGROUP_FEATURE_QUAD_BIT) == 0 ||
        (subgroup.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) == 0) {
        return "FSR 3.1 needs subgroup quad operations in compute shaders";
    }
    return nullptr;
}

Result<std::unique_ptr<Fsr3>> Fsr3::Create(const graphics::VulkanDevice& device, std::mutex& queue_lock) {
    if (const char* const missing = Unsupported(device)) return fail(missing);
    std::unique_ptr<Fsr3> out(new Fsr3(device, queue_lock));
    NIGHTCAP_TRY_VOID(out->Init());
    return out;
}

Result<void> Fsr3::Init() {
    NIGHTCAP_TRY_VOID(Upscaler::Init(kPoolSizes, kPasses));
    struct Made {
        std::span<const parts::Binding> bindings;
        std::span<const std::uint32_t> code;
        std::uint32_t push = 0;
    };
    const std::array<Made, kPasses> made{
        {{kInputsBindings, kFsr3Inputs, sizeof(InputsPush)},
         {kPrepareInputsBindings, kFsr3PrepareInputs},
         {kLumaPyramidBindings, kFsr3LumaPyramid},
         {kShadingChangePyramidBindings, kFsr3ShadingChangePyramid},
         {kShadingChangeBindings, kFsr3ShadingChange},
         {kPrepareReactivityBindings, kFsr3PrepareReactivity},
         {kLumaInstabilityBindings, kFsr3LumaInstability},
         {kAccumulateBindings, kFsr3Accumulate}}};
    const VkDevice device = device_.device();
    for (std::size_t i = 0; i < kPasses; ++i) {
        Stage& stage = stages_[i];
        NIGHTCAP_TRY(set, parts::SetLayout(device, made[i].bindings, VK_SHADER_STAGE_COMPUTE_BIT));
        stage.set = set;
        NIGHTCAP_TRY(layout, parts::PipelineLayout(device, stage.set, made[i].push, VK_SHADER_STAGE_COMPUTE_BIT));
        stage.layout = layout;
        NIGHTCAP_TRY(pipeline, parts::Compute(device, stage.layout, made[i].code));
        stage.pipeline = pipeline;
    }
    return {};
}

Fsr3::~Fsr3() {
    const VkDevice device = device_.device();
    WaitIdle();
    for (Image* image : Images()) Destroy(*image);
    for (const Stage& stage : stages_) {
        if (stage.pipeline != VK_NULL_HANDLE) vkDestroyPipeline(device, stage.pipeline, nullptr);
        if (stage.layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, stage.layout, nullptr);
        if (stage.set != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, stage.set, nullptr);
    }
}

std::vector<Upscaler::Image*> Fsr3::Images() {
    return {&motion_,          &reactive_,         &accumulation_[0],
            &accumulation_[1], &luma_[0],          &luma_[1],
            &upscaled_[0],     &upscaled_[1],      &luma_history_[0],
            &luma_history_[1], &intermediate_,     &shading_change_,
            &new_locks_,       &spd_mips_,         &farthest_depth_mip1_,
            &spd_atomic_,      &dilated_reactive_, &frame_info_,
            &dilated_motion_,  &dilated_depth_,    &previous_nearest_depth_,
            &exposure_,        &transparency_,     &held_luma_[0],
            &held_luma_[1]};
}

Result<void> Fsr3::MakeImages(VkExtent2D render, VkExtent2D display) {
    constexpr VkImageUsageFlags kCleared = kReadWrite | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    constexpr VkImageUsageFlags kConstant = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const VkExtent2D half = Half(render);
    const VkExtent2D one{1, 1};
    struct Made {
        Image* image;
        VkExtent2D size;
        VkFormat format;
        VkImageUsageFlags usage;
        std::uint32_t levels = 1;
    };
    const Made made[] = {
        {&motion_, render, VK_FORMAT_R16G16_SFLOAT, kReadWrite},
        {&reactive_, render, VK_FORMAT_R8_UNORM, kReadWrite},
        {&held_luma_[0], render, VK_FORMAT_R16_SFLOAT, kCleared},
        {&held_luma_[1], render, VK_FORMAT_R16_SFLOAT, kCleared},
        {&accumulation_[0], render, VK_FORMAT_R8_UNORM, kCleared},
        {&accumulation_[1], render, VK_FORMAT_R8_UNORM, kCleared},
        {&luma_[0], render, VK_FORMAT_R16_SFLOAT, kCleared},
        {&luma_[1], render, VK_FORMAT_R16_SFLOAT, kCleared},
        {&upscaled_[0], display, VK_FORMAT_R16G16B16A16_SFLOAT, kCleared},
        {&upscaled_[1], display, VK_FORMAT_R16G16B16A16_SFLOAT, kCleared},
        {&luma_history_[0], render, VK_FORMAT_R16G16B16A16_SFLOAT, kCleared},
        {&luma_history_[1], render, VK_FORMAT_R16G16B16A16_SFLOAT, kCleared},
        {&intermediate_, render, VK_FORMAT_R16_SFLOAT, kReadWrite},
        {&shading_change_, half, VK_FORMAT_R8_UNORM, kReadWrite},
        {&new_locks_, display, VK_FORMAT_R8_UNORM, kCleared},
        {&spd_mips_, half, VK_FORMAT_R16G16_SFLOAT, kCleared,
         static_cast<std::uint32_t>(std::bit_width(std::max(half.width, half.height)))},
        {&farthest_depth_mip1_, half, VK_FORMAT_R16_SFLOAT, kReadWrite},
        {&spd_atomic_, one, VK_FORMAT_R32_UINT, kCleared},
        {&dilated_reactive_, render, VK_FORMAT_R8G8B8A8_UNORM, kReadWrite},
        {&frame_info_, one, VK_FORMAT_R32G32B32A32_SFLOAT, kCleared},
        {&dilated_motion_, render, VK_FORMAT_R16G16_SFLOAT, kReadWrite},
        {&dilated_depth_, render, VK_FORMAT_R32_SFLOAT, kReadWrite},
        {&previous_nearest_depth_, render, VK_FORMAT_R32_UINT, kCleared},
        {&exposure_, one, VK_FORMAT_R32G32_SFLOAT, kConstant},
        {&transparency_, one, VK_FORMAT_R8_UNORM, kConstant},
    };
    for (const Made& one_image : made) {
        NIGHTCAP_TRY(image, MakeImage(one_image.size, one_image.format, one_image.usage, one_image.levels));
        *one_image.image = image;
    }
    return {};
}

void Fsr3::Prepare(VkCommandBuffer commands) {
    // Everything FidelityFX reads before it has written: its first-run clears,
    // the history it blends with nothing, the locks and the constant inputs.
    const VkClearColorValue zero{};
    for (const Image* image :
         {&accumulation_[0], &accumulation_[1], &luma_[0], &luma_[1], &upscaled_[0], &upscaled_[1], &luma_history_[0],
          &luma_history_[1], &new_locks_, &spd_atomic_, &exposure_, &transparency_, &held_luma_[0], &held_luma_[1]}) {
        Clear(commands, image->image, zero);
    }
    odd_ = false;
    jitter_phases_ = 0.0F;
}

Result<void> Fsr3::RecordPasses(VkCommandBuffer commands, const SceneInputs& inputs, const Frame& frame) {
    const VkExtent2D render = inputs.render;
    const VkExtent2D display = inputs.display;
    const bool reset = frame.reset;

    const auto now = std::chrono::steady_clock::now();
    const float delta_time =
        last_record_ ? std::clamp(std::chrono::duration<float>(now - *last_record_).count(), 0.0F, 1.0F) : 0.0F;
    last_record_ = now;
    const float phases = static_cast<float>(JitterPhases(render.width, display.width));
    if (reset || jitter_phases_ == 0.0F) {
        jitter_phases_ = phases;
    } else if (phases > jitter_phases_) {
        jitter_phases_ += 1.0F;
    } else if (phases < jitter_phases_) {
        jitter_phases_ -= 1.0F;
    }
    frame_index_ = reset ? 0.0F : frame_index_ + 1.0F;

    const float tan_half_x = inputs.camera.tan_half_fov_x;
    const float aspect = static_cast<float>(render.width) / static_cast<float>(render.height);
    Constants constants{};
    constants.render[0] = constants.previous_render[0] = constants.max_render[0] =
        static_cast<std::int32_t>(render.width);
    constants.render[1] = constants.previous_render[1] = constants.max_render[1] =
        static_cast<std::int32_t>(render.height);
    constants.upscale[0] = constants.previous_upscale[0] = constants.max_upscale[0] =
        static_cast<std::int32_t>(display.width);
    constants.upscale[1] = constants.previous_upscale[1] = constants.max_upscale[1] =
        static_cast<std::int32_t>(display.height);
    // Infinite far plane, 0 near: view depth = [1] / (depth - [0]).
    constants.device_to_view_depth[0] = 1.0F + FLT_EPSILON;
    constants.device_to_view_depth[1] = -kNear - FLT_EPSILON;
    constants.device_to_view_depth[2] = tan_half_x;
    constants.device_to_view_depth[3] = tan_half_x / aspect;
    constants.jitter[0] = inputs.camera.jitter[0];
    constants.jitter[1] = inputs.camera.jitter[1];
    constants.previous_jitter[0] = previous_jitter_[0];
    constants.previous_jitter[1] = previous_jitter_[1];
    previous_jitter_ = inputs.camera.jitter;
    constants.motion_vector_scale[0] = 1.0F;
    constants.motion_vector_scale[1] = 1.0F;
    constants.downscale[0] = static_cast<float>(render.width) / static_cast<float>(display.width);
    constants.downscale[1] = static_cast<float>(render.height) / static_cast<float>(display.height);
    constants.tan_half_fov = tan_half_x;
    constants.jitter_sequence_length = jitter_phases_;
    constants.delta_time = delta_time;
    constants.delta_pre_exposure = 1.0F;
    constants.view_space_to_meters = kStudsToMeters;
    constants.frame_index = frame_index_;
    // The SDK's defaults.
    constants.velocity_factor = 1.0F;
    constants.reactiveness_scale = 1.0F;
    constants.shading_change_scale = 1.0F;
    constants.accumulation_added_per_frame = 1.0F / 3.0F;
    constants.min_disocclusion_accumulation = -1.0F / 3.0F;
    std::memcpy(frame.mapped, &constants, sizeof constants);

    // SPD's tiles of 64 pixels over the render size.
    const std::uint32_t spd_x = (render.width - 1) / 64 + 1;
    const std::uint32_t spd_y = (render.height - 1) / 64 + 1;
    SpdConstants spd{};
    spd.mips = std::min(static_cast<std::uint32_t>(std::bit_width(std::max(render.width, render.height))) - 1, 12U);
    spd.work_groups = spd_x * spd_y;
    spd.render[0] = render.width;
    spd.render[1] = render.height;
    std::memcpy(static_cast<char*>(frame.mapped) + kSpdAt, &spd, sizeof spd);

    std::array<VkDescriptorSet, kPasses> sets{};
    for (std::size_t i = 0; i < kPasses; ++i) {
        NIGHTCAP_TRY(set, Allocate(frame.pool, stages_[i].set));
        sets[i] = set;
    }
    const Image& accumulation_read = accumulation_[odd_ ? 1 : 0];
    const Image& accumulation_write = accumulation_[odd_ ? 0 : 1];
    const Image& upscaled_read = upscaled_[odd_ ? 1 : 0];
    const Image& upscaled_write = upscaled_[odd_ ? 0 : 1];
    const Image& history_read = luma_history_[odd_ ? 1 : 0];
    const Image& history_write = luma_history_[odd_ ? 0 : 1];
    const Image& luma = luma_[odd_ ? 1 : 0];
    const Image& previous_luma = luma_[odd_ ? 0 : 1];
    // A one-level chain has no per-level views: its whole view is level 0.
    const auto spd_level = [this](std::size_t level) {
        if (spd_mips_.levels.empty()) return spd_mips_.view;
        return spd_mips_.levels[std::min(level, spd_mips_.levels.size() - 1)];
    };
    const bool opaque = inputs.opaque != VK_NULL_HANDLE;
    const VkSampler nearest = Upscaler::nearest();

    parts::Writes writes;
    const VkDescriptorSet in = sets[kInputs];
    writes.Sampled(in, 0, nearest, frame.depth, VK_IMAGE_LAYOUT_GENERAL)
        .Sampled(in, 1, nearest, inputs.color, inputs.color_layout)
        .Sampled(in, 2, nearest, opaque ? inputs.opaque : inputs.color,
                 opaque ? inputs.opaque_layout : inputs.color_layout)
        .Storage(in, 3, motion_.view)
        .Storage(in, 4, reactive_.view)
        .Sampled(in, 5, nearest, frame.previous_depth, VK_IMAGE_LAYOUT_GENERAL)
        .Sampled(in, 6, linear(), held_luma_[odd_ ? 0 : 1].view, VK_IMAGE_LAYOUT_GENERAL)
        .Storage(in, 7, held_luma_[odd_ ? 1 : 0].view);
    const auto cb = [&](VkDescriptorSet set, std::uint32_t binding) {
        writes.Buffer(set, binding, params(), frame.offset, sizeof(Constants));
    };
    const auto spd_cb = [&](VkDescriptorSet set, std::uint32_t binding) {
        writes.Buffer(set, binding, params(), frame.offset + kSpdAt, sizeof(SpdConstants));
    };

    const VkDescriptorSet prepare = sets[kPrepareInputs];
    writes.Texture(prepare, 0, motion_.view)
        .Texture(prepare, 1, frame.depth)
        .Texture(prepare, 2, inputs.color, inputs.color_layout)
        .Storage(prepare, 3, dilated_motion_.view)
        .Storage(prepare, 4, dilated_depth_.view)
        .Storage(prepare, 5, previous_nearest_depth_.view)
        .Storage(prepare, 6, intermediate_.view)
        .Storage(prepare, 7, luma.view);
    cb(prepare, 8);

    const VkDescriptorSet luma_pyramid = sets[kLumaPyramid];
    writes.Texture(luma_pyramid, 0, luma.view)
        .Texture(luma_pyramid, 1, intermediate_.view)
        .Storage(luma_pyramid, 2, spd_atomic_.view)
        .Storage(luma_pyramid, 3, frame_info_.view)
        .Storage(luma_pyramid, 10, farthest_depth_mip1_.view);
    for (std::uint32_t level = 0; level < 6; ++level) writes.Storage(luma_pyramid, 4 + level, spd_level(level));
    cb(luma_pyramid, 11);
    spd_cb(luma_pyramid, 12);

    const VkDescriptorSet change_pyramid = sets[kShadingChangePyramid];
    writes.Texture(change_pyramid, 0, luma.view)
        .Texture(change_pyramid, 1, previous_luma.view)
        .Texture(change_pyramid, 2, dilated_motion_.view)
        .Texture(change_pyramid, 3, exposure_.view)
        .Storage(change_pyramid, 4, spd_atomic_.view);
    for (std::uint32_t level = 0; level < 6; ++level) writes.Storage(change_pyramid, 5 + level, spd_level(level));
    cb(change_pyramid, 11);
    spd_cb(change_pyramid, 12);

    const VkDescriptorSet change = sets[kShadingChange];
    writes.Texture(change, 0, spd_mips_.view)
        .Storage(change, 1, shading_change_.view)
        .Sampler(change, kLinearBinding, linear());
    cb(change, 2);

    const VkDescriptorSet reactivity = sets[kPrepareReactivity];
    writes.Texture(reactivity, 0, previous_nearest_depth_.view)
        .Texture(reactivity, 1, dilated_motion_.view)
        .Texture(reactivity, 2, dilated_depth_.view)
        .Texture(reactivity, 3, reactive_.view)
        .Texture(reactivity, 4, transparency_.view)
        .Texture(reactivity, 5, accumulation_read.view)
        .Texture(reactivity, 6, shading_change_.view)
        .Texture(reactivity, 7, luma.view)
        .Texture(reactivity, 8, exposure_.view)
        .Storage(reactivity, 9, dilated_reactive_.view)
        .Storage(reactivity, 10, new_locks_.view)
        .Storage(reactivity, 11, accumulation_write.view)
        .Sampler(reactivity, kLinearBinding, linear());
    cb(reactivity, 12);

    const VkDescriptorSet instability = sets[kLumaInstability];
    writes.Texture(instability, 0, exposure_.view)
        .Texture(instability, 1, dilated_reactive_.view)
        .Texture(instability, 2, dilated_motion_.view)
        .Texture(instability, 3, frame_info_.view)
        .Texture(instability, 4, history_read.view)
        .Texture(instability, 5, farthest_depth_mip1_.view)
        .Texture(instability, 6, luma.view)
        .Storage(instability, 7, history_write.view)
        .Storage(instability, 8, intermediate_.view)
        .Sampler(instability, kLinearBinding, linear());
    cb(instability, 9);

    const VkDescriptorSet accumulate = sets[kAccumulate];
    writes.Texture(accumulate, 0, exposure_.view)
        .Texture(accumulate, 1, dilated_reactive_.view)
        .Texture(accumulate, 2, dilated_motion_.view)
        .Texture(accumulate, 3, upscaled_read.view)
        .Texture(accumulate, 5, farthest_depth_mip1_.view)
        .Texture(accumulate, 6, luma.view)
        .Texture(accumulate, 7, intermediate_.view)
        .Texture(accumulate, 8, inputs.color, inputs.color_layout)
        .Storage(accumulate, 9, upscaled_write.view)
        .Storage(accumulate, 10, output().view)
        .Storage(accumulate, 11, new_locks_.view)
        .Sampler(accumulate, kLinearBinding, linear());
    cb(accumulate, 12);
    writes.Send(device_.device());

    // The SDK's clears: each frame the reprojected depth (to the far plane,
    // 1.0's bits), the SPD counter and mips; on a reset the accumulation it
    // reads and the frame info.
    if (inputs.step) inputs.step("clears");
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
    VkClearColorValue far{};
    far.uint32[0] = std::bit_cast<std::uint32_t>(1.0F);
    Clear(commands, previous_nearest_depth_.image, far);
    const VkClearColorValue zero{};
    Clear(commands, spd_atomic_.image, zero);
    Clear(commands, spd_mips_.image, zero);
    if (reset) {
        Clear(commands, accumulation_read.image, zero);
        VkClearColorValue info{};
        info.float32[0] = -1.0F;
        info.float32[1] = 1.0F;
        Clear(commands, frame_info_.image, info);
    }
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);

    InputsPush push{};
    std::memcpy(push.clip_to_previous, inputs.camera.clip_to_previous_columns.data(), sizeof push.clip_to_previous);
    push.render[0] = render.width;
    push.render[1] = render.height;
    push.has_opaque = opaque ? 1 : 0;
    push.reset = reset ? 1 : 0;
    push.jitter[0] = inputs.camera.jitter[0];
    push.jitter[1] = inputs.camera.jitter[1];
    push.previous_jitter[0] = constants.previous_jitter[0];
    push.previous_jitter[1] = constants.previous_jitter[1];
    vkCmdPushConstants(commands, stages_[kInputs].layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);

    const VkExtent2D change_size{render.width / 2, render.height / 2};
    const std::array<std::array<std::uint32_t, 2>, kPasses> groups{{
        {parts::Groups(render.width), parts::Groups(render.height)},
        {parts::Groups(render.width), parts::Groups(render.height)},
        {spd_x, spd_y},
        {spd_x, spd_y},
        {parts::Groups(change_size.width), parts::Groups(change_size.height)},
        {parts::Groups(render.width), parts::Groups(render.height)},
        {parts::Groups(render.width), parts::Groups(render.height)},
        {parts::Groups(display.width), parts::Groups(display.height)},
    }};
    static_assert(std::size(kStepNames) == kPasses);
    for (std::size_t i = 0; i < kPasses; ++i) {
        if (i != 0)
            parts::Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
        if (inputs.step) inputs.step(kStepNames[i]);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, stages_[i].pipeline);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, stages_[i].layout, 0, 1, &sets[i], 0,
                                nullptr);
        vkCmdDispatch(commands, groups[i][0], groups[i][1], 1);
    }
    odd_ = !odd_;
    return {};
}

}  // namespace nightcap::upscale
