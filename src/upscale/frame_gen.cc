// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/frame_gen.h"

#include <vk_mem_alloc.h>

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <span>
#include <utility>

#include "ffx_shared.h"
#include "nightcap/upscale/fsr3.h"
#include "shaders.inc"
#include "vulkan_parts.h"

namespace nightcap::upscale {

using graphics::VulkanFail;

namespace {

constexpr VkDescriptorType T = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
constexpr VkDescriptorType S = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
constexpr VkDescriptorType U = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
constexpr VkDescriptorType B = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
// Frame interpolation's linear clamp sampler.
constexpr std::uint32_t kLinearBinding = 1000;
constexpr parts::Binding L{kLinearBinding, VK_DESCRIPTOR_TYPE_SAMPLER};

// Each pass's bindings as its SPIR-V declares them; the SDK's other
// bindings are compiled out.
constexpr parts::Binding kOfPrepareLumaBindings[] = {{0, T}, {1, S}, {2, U}};
constexpr parts::Binding kOfLumaPyramidBindings[] = {{0, S}, {1, S}, {2, S}, {3, S}, {4, S}, {5, S}, {6, S}};
constexpr parts::Binding kOfSceneHistogramBindings[] = {{0, T}, {1, S}, {2, U}};
constexpr parts::Binding kOfSceneDivergenceBindings[] = {{0, S}, {1, S}, {2, S}, {3, S}};
constexpr parts::Binding kOfSearchBindings[] = {{0, T}, {1, T}, {2, S}, {3, S}, {4, U}};
constexpr parts::Binding kOfFilterBindings[] = {{0, T}, {1, S}};
constexpr parts::Binding kOfScaleBindings[] = {{0, T}, {1, T}, {2, T}, {3, S}, {4, S}, {5, U}};
constexpr parts::Binding kFiSetupBindings[] = {{0, T}, {1, S}, {2, S}, {3, S}, {4, S}, {5, S}, {6, B}, {7, U}};
constexpr parts::Binding kFiReconstructAndDilateBindings[] = {{0, T}, {1, T}, {2, S}, {3, S}, {4, S}, {5, U}};
constexpr parts::Binding kFiReconstructPreviousDepthBindings[] = {{0, T}, {1, T}, {3, T}, {4, S}, {5, U}, L};
constexpr parts::Binding kFiGameMotionBindings[] = {{0, T}, {1, T}, {2, T}, {3, T}, {4, T}, {5, S}, {6, S}, {7, U}, L};
constexpr parts::Binding kFiGameMotionPyramidBindings[] = {{0, T},  {1, T},  {2, B},  {3, S},  {4, S},  {5, S},
                                                           {6, S},  {7, S},  {8, S},  {9, S},  {10, S}, {11, S},
                                                           {12, S}, {13, S}, {14, S}, {16, U}, {17, U}};
constexpr parts::Binding kFiFlowMotionBindings[] = {{0, T}, {3, T}, {4, T}, {6, S}, {7, S}, {8, U}, L};
constexpr parts::Binding kFiDisocclusionBindings[] = {{0, T}, {1, T}, {2, T}, {3, T}, {4, T},
                                                      {5, T}, {6, T}, {7, S}, {8, U}, L};
constexpr parts::Binding kFiInterpolateBindings[] = {{0, T}, {1, T}, {2, T}, {3, T}, {4, T},  {5, T},
                                                     {6, T}, {7, T}, {8, B}, {9, S}, {10, U}, L};
constexpr parts::Binding kFiInpaintingPyramidBindings[] = {{0, T},  {1, B},  {2, S},  {3, S}, {4, S},  {5, S},
                                                           {6, S},  {7, S},  {8, S},  {9, S}, {10, S}, {11, S},
                                                           {12, S}, {13, S}, {15, U}, {16, U}};
constexpr parts::Binding kFiInpaintBindings[] = {{0, T}, {1, T}, {2, T}, {3, T}, {7, S}, {8, U}};
constexpr parts::Binding kMotionTilesBindings[] = {{0, T}, {1, S}};
constexpr parts::Binding kGameMotionGatherBindings[] = {{0, T}, {1, T}, {2, T}, {3, T}, {5, S},
                                                        {6, S}, {7, U}, {8, S}, {9, T}, L};
constexpr std::uint32_t kMotionTile = 16;
// depth.comp's, which camera_motion.comp shares.
constexpr parts::Binding kFromCameraBindings[] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER}, {1, S}};

// One frame's 36 sets: 24 for optical flow's seven levels, 10 for
// interpolation, 2 for depth and motion from the camera.
constexpr std::uint32_t kSets = 36;
constexpr VkDescriptorPoolSize kPoolSizes[] = {
    {T, 80}, {S, 95}, {U, 28}, {B, 4}, {VK_DESCRIPTOR_TYPE_SAMPLER, 6}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4}};

struct ResolvePush {
    std::uint32_t size[2];
    std::uint32_t stride;
};

struct CameraMotionPush {
    float clip_to_previous[16];
    std::uint32_t render[2];
};

// Must match cbFI in ffx_frameinterpolation_callbacks_glsl.h, std140.
struct FiConstants {
    std::int32_t render[2];
    std::int32_t display[2];
    float display_rcp[2];
    float camera_near;
    float camera_far;
    std::int32_t upscaler_target[2];
    std::int32_t mode;
    std::int32_t reset;
    float device_to_view_depth[4];
    float delta_time;
    std::int32_t hudless_attached;
    std::int32_t distortion_size[2];
    float flow_scale[2];
    std::int32_t flow_block_size;
    std::uint32_t dispatch_flags;
    std::int32_t max_render[2];
    std::int32_t flow_half_res;
    std::int32_t instances;
    std::int32_t rect_base[2];
    std::int32_t rect_size[2];
    float debug_bar[3];
    std::uint32_t transfer_function;
    float min_max_luminance[2];
    float tan_half_fov;
    std::int32_t pad;
    float jitter[2];
    float motion_vector_scale[2];
};
static_assert(sizeof(FiConstants) == 176);

struct PyramidConstants {
    std::uint32_t mips;
    std::uint32_t work_groups;
    std::uint32_t work_group_offset[2];
};

// cbOF, std140.
struct FlowConstants {
    std::int32_t luma[2];
    std::uint32_t level;
    std::uint32_t level_count;
    std::uint32_t frame_index;
    std::uint32_t transfer_function;
    float min_max_luminance[2];
};

// Each block at the largest offset alignment Vulkan allows; one per flow level.
constexpr VkDeviceSize kFiAt = 0;
constexpr VkDeviceSize kGamePyramidAt = 256;
constexpr VkDeviceSize kInpaintingPyramidAt = 512;
constexpr VkDeviceSize kFlowAt = 768;
constexpr VkDeviceSize kBlock = 256;

constexpr std::uint32_t kBlockSize = 8;
// The scene change histograms: 256 bins in each of 3x3 strata.
constexpr std::uint32_t kStrata = 3;
constexpr VkExtent2D kHistogram{256 * kStrata * kStrata, 1};

constexpr VkImageSubresourceRange kWhole{VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1};

void Clear(VkCommandBuffer commands, VkImage image, const VkClearColorValue& value) {
    vkCmdClearColorImage(commands, image, VK_IMAGE_LAYOUT_GENERAL, &value, 1, &kWhole);
}

// Depth's far plane, 1.0, as the bits of an R32_UINT image.
VkClearColorValue FarDepth() {
    VkClearColorValue far{};
    far.uint32[0] = std::bit_cast<std::uint32_t>(1.0F);
    return far;
}

// Each flow level's size: blocks of 8, then halved rounding up.
std::array<VkExtent2D, 7> FlowSizes(VkExtent2D display) {
    std::array<VkExtent2D, 7> out{};
    out[0] = {parts::Groups(display.width, kBlockSize), parts::Groups(display.height, kBlockSize)};
    for (std::size_t i = 1; i < out.size(); ++i) out[i] = {(out[i - 1].width + 1) / 2, (out[i - 1].height + 1) / 2};
    return out;
}

template <typename Image>
VkImageView Level(const Image& image, std::size_t level) {
    if (image.levels.empty()) return image.view;
    return image.levels[std::min(level, image.levels.size() - 1)];
}

std::uint32_t Levels(VkExtent2D size) {
    return static_cast<std::uint32_t>(std::bit_width(std::max(size.width, size.height)));
}

}  // namespace

bool FrameGen::Shape::operator==(const Shape& other) const {
    return render.width == other.render.width && render.height == other.render.height &&
           display.width == other.display.width && display.height == other.display.height &&
           color_format == other.color_format && dilates == other.dilates && from_camera == other.from_camera &&
           scatter_motion == other.scatter_motion;
}

const char* FrameGen::Unsupported(const graphics::VulkanDevice& device) {
    if (const char* const missing = Fsr3::Unsupported(device)) return missing;
    if (!device.features().shaderStorageImageWriteWithoutFormat ||
        !device.features().shaderStorageImageReadWithoutFormat) {
        return "frame generation needs storage images without a format";
    }
    // Optical flow's search sums across subgroups.
    VkPhysicalDeviceSubgroupProperties subgroup{};
    subgroup.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
    VkPhysicalDeviceProperties2 properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties.pNext = &subgroup;
    vkGetPhysicalDeviceProperties2(device.physical_device(), &properties);
    if ((subgroup.supportedOperations & VK_SUBGROUP_FEATURE_ARITHMETIC_BIT) == 0) {
        return "frame generation needs subgroup arithmetic in compute shaders";
    }
    return nullptr;
}

Result<std::unique_ptr<FrameGen>> FrameGen::Create(const graphics::VulkanDevice& device, std::mutex& queue_lock) {
    if (const char* const missing = Unsupported(device)) return fail(missing);
    std::unique_ptr<FrameGen> out(new FrameGen(device, queue_lock));
    NIGHTCAP_TRY_VOID(out->Init());
    return out;
}

Result<void> FrameGen::Init() {
    NIGHTCAP_TRY_VOID(InitHost(kPoolSizes, kSets, kFlowAt + kFlowLevels * kBlock));
    struct Made {
        std::span<const parts::Binding> bindings;
        std::span<const std::uint32_t> code;
        std::uint32_t push = 0;
    };
    const std::array<Made, kPasses> made{{
        {kOfPrepareLumaBindings, ::kOfPrepareLuma},
        {kOfLumaPyramidBindings, ::kOfLumaPyramid},
        {kOfSceneHistogramBindings, ::kOfSceneHistogram},
        {kOfSceneDivergenceBindings, ::kOfSceneDivergence},
        {kOfSearchBindings, ::kOfSearch},
        {kOfFilterBindings, ::kOfFilter},
        {kOfScaleBindings, ::kOfScale},
        {kFiSetupBindings, ::kFiSetup},
        {kFiReconstructAndDilateBindings, ::kFiReconstructAndDilate},
        {kFiReconstructPreviousDepthBindings, ::kFiReconstructPreviousDepth},
        {kFiGameMotionBindings, ::kFiGameMotion},
        {kFiGameMotionPyramidBindings, ::kFiGameMotionPyramid},
        {kFiFlowMotionBindings, ::kFiFlowMotion},
        {kFiDisocclusionBindings, ::kFiDisocclusion},
        {kFiInterpolateBindings, ::kFiInterpolate},
        {kFiInpaintingPyramidBindings, ::kFiInpaintingPyramid},
        {kFiInpaintBindings, ::kFiInpaint},
        {kFromCameraBindings, ::kFrameGenDepth, sizeof(ResolvePush)},
        {kFromCameraBindings, ::kFrameGenDepthMultisampled, sizeof(ResolvePush)},
        {kFromCameraBindings, ::kCameraMotion, sizeof(CameraMotionPush)},
        {kMotionTilesBindings, ::kMotionTiles},
        {kGameMotionGatherBindings, ::kGameMotionGather},
    }};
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

    VkBufferCreateInfo buffer{};
    buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer.size = 2 * sizeof(std::uint32_t);
    buffer.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (const VkResult result =
            vmaCreateBuffer(device_.allocator(), &buffer, &allocation, &counters_, &counters_memory_, nullptr);
        result != VK_SUCCESS) {
        return VulkanFail("vmaCreateBuffer", result);
    }
    return {};
}

FrameGen::~FrameGen() {
    const VkDevice device = device_.device();
    WaitIdle();
    for (Image* image : Images()) Destroy(*image);
    FreeRetired(true);
    if (counters_ != VK_NULL_HANDLE) vmaDestroyBuffer(device_.allocator(), counters_, counters_memory_);
    for (const Stage& stage : stages_) {
        if (stage.pipeline != VK_NULL_HANDLE) vkDestroyPipeline(device, stage.pipeline, nullptr);
        if (stage.layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, stage.layout, nullptr);
        if (stage.set != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, stage.set, nullptr);
    }
}

std::vector<PassHost::Image*> FrameGen::Images() {
    std::vector<Image*> out{
        &flow_input_[0], &flow_input_[1], &flow_vector_,        &scene_histogram_,    &scene_previous_histogram_,
        &scene_temp_,    &scene_change_,  &interpolated_depth_, &game_motion_x_,      &game_motion_y_,
        &flow_motion_x_, &flow_motion_y_, &disocclusion_,       &inpainting_pyramid_, &previous_color_,
        &distortion_,    &output_,        &dilated_depth_,      &dilated_motion_,     &previous_depth_,
        &camera_depth_,  &camera_motion_, &motion_tiles_};
    for (auto& family : flow_) {
        for (Image& level : family) out.push_back(&level);
    }
    return out;
}

Result<void> FrameGen::Resize(VkCommandBuffer commands, const Shape& shape) {
    std::vector<Image> retired;
    for (Image* image : Images()) {
        if (image->image != VK_NULL_HANDLE) retired.push_back(std::exchange(*image, {}));
    }
    Retire(std::move(retired));
    ForgetBytes();
    shape_ = {};
    valid_ = false;

    const VkExtent2D render = shape.render;
    const VkExtent2D display = shape.display;
    if (Levels(display) < kFlowLevels) return fail("frame generation needs a display at least 64 pixels across");
    constexpr VkImageUsageFlags kCleared = kReadWrite | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    constexpr VkImageUsageFlags kConstant = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const VkExtent2D half{std::max(1U, display.width / 2), std::max(1U, display.height / 2)};
    const std::array<VkExtent2D, 7> flow = FlowSizes(display);
    struct Made {
        Image* image;
        VkExtent2D size;
        VkFormat format;
        VkImageUsageFlags usage;
        std::uint32_t levels = 1;
    };
    std::vector<Made> made{
        {&flow_input_[0], display, VK_FORMAT_R8_UINT, kCleared, kFlowLevels},
        {&flow_input_[1], display, VK_FORMAT_R8_UINT, kCleared, kFlowLevels},
        {&flow_vector_, flow[0], VK_FORMAT_R16G16_SINT, kReadWrite},
        {&scene_histogram_, kHistogram, VK_FORMAT_R32_UINT, kCleared},
        {&scene_previous_histogram_, kHistogram, VK_FORMAT_R32_SFLOAT, kCleared},
        {&scene_temp_, {3, 1}, VK_FORMAT_R32_UINT, kCleared},
        {&scene_change_, {3, 1}, VK_FORMAT_R32_UINT, kCleared},
        {&interpolated_depth_, render, VK_FORMAT_R32_UINT, kCleared},
        {&game_motion_x_, render, VK_FORMAT_R32_UINT, kReadWrite},
        {&game_motion_y_, render, VK_FORMAT_R32_UINT, kReadWrite},
        {&flow_motion_x_, render, VK_FORMAT_R32_UINT, kReadWrite},
        {&flow_motion_y_, render, VK_FORMAT_R32_UINT, kReadWrite},
        {&disocclusion_, render, VK_FORMAT_R8G8_UNORM, kReadWrite},
        {&inpainting_pyramid_, half, VK_FORMAT_R16G16B16A16_SFLOAT, kReadWrite, Levels(half)},
        {&previous_color_, display, shape.color_format, kConstant},
        {&distortion_, {1, 1}, VK_FORMAT_R8G8_UNORM, kConstant},
    };
    for (std::size_t family = 0; family < 2; ++family) {
        for (std::size_t level = 0; level < kFlowLevels; ++level) {
            made.push_back({&flow_[family][level], flow[level], VK_FORMAT_R16G16_SINT, kReadWrite});
        }
    }
    if (shape.dilates) {
        made.push_back({&dilated_depth_, render, VK_FORMAT_R32_SFLOAT, kReadWrite});
        made.push_back({&dilated_motion_, render, VK_FORMAT_R16G16_SFLOAT, kReadWrite});
        made.push_back({&previous_depth_, render, VK_FORMAT_R32_UINT, kCleared});
    }
    if (!shape.scatter_motion) {
        made.push_back(
            {&motion_tiles_,
             {parts::Groups(render.width, kMotionTile), parts::Groups(render.height, kMotionTile)},
             VK_FORMAT_R16G16B16A16_SFLOAT,
             kReadWrite});
    }
    if (shape.from_camera) {
        made.push_back({&camera_depth_, render, VK_FORMAT_R32_SFLOAT, kReadWrite});
        made.push_back({&camera_motion_, render, VK_FORMAT_R16G16_SFLOAT, kReadWrite});
    }
    for (const Made& one : made) {
        NIGHTCAP_TRY(image, MakeImage(one.size, one.format, one.usage, one.levels));
        *one.image = image;
    }
    std::vector<VkImage> images;
    for (Image* image : Images()) {
        if (image->image != VK_NULL_HANDLE) images.push_back(image->image);
    }
    parts::ToGeneral(commands, images);
    // Read before anything writes them: no distortion, a black first frame.
    const VkClearColorValue zero{};
    for (const Image* image : {&distortion_, &previous_color_}) Clear(commands, image->image, zero);
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
    shape_ = shape;
    std::fprintf(stderr, "[framegen] %ux%u -> %ux%u, %.1f MiB of images\n", render.width, render.height, display.width,
                 display.height, static_cast<double>(bytes()) / (1024.0 * 1024.0));
    return {};
}

Result<void> FrameGen::MakeOutput(VkCommandBuffer commands) {
    const std::uint64_t before = bytes();
    constexpr VkImageUsageFlags kUsage = kReadWrite | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    NIGHTCAP_TRY(image, MakeImage(shape_.display, VK_FORMAT_R16G16B16A16_SFLOAT, kUsage));
    output_ = image;
    parts::ToGeneral(commands, std::span(&output_.image, 1));
    Clear(commands, output_.image, VkClearColorValue{});
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
    std::fprintf(stderr, "[framegen] output image for copies, %.1f MiB more\n",
                 static_cast<double>(bytes() - before) / (1024.0 * 1024.0));
    return {};
}

void FrameGen::Dispatch(VkCommandBuffer commands, Pass pass, VkDescriptorSet set, std::uint32_t x, std::uint32_t y,
                        std::uint32_t z) {
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, stages_[pass].pipeline);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, stages_[pass].layout, 0, 1, &set, 0, nullptr);
    vkCmdDispatch(commands, x, y, z);
}

Result<void> FrameGen::Record(VkCommandBuffer commands, const FrameGenInputs& inputs) {
    const VkExtent2D display = inputs.display;
    if (inputs.render.width == 0 || inputs.render.height == 0 || display.width == 0 || display.height == 0 ||
        inputs.color == VK_NULL_HANDLE || inputs.color_image == VK_NULL_HANDLE) {
        return fail("frame generation needs a frame and its sizes");
    }
    if (inputs.color_layout != VK_IMAGE_LAYOUT_GENERAL && inputs.color_layout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
        return fail("frame generation copies its frame, which must be in GENERAL or TRANSFER_SRC_OPTIMAL");
    }
    const bool dilates = !inputs.dilated;
    const bool from_camera = dilates && inputs.depth == VK_NULL_HANDLE && inputs.scene_depth != VK_NULL_HANDLE;
    if (dilates && !from_camera && (inputs.depth == VK_NULL_HANDLE || inputs.motion == VK_NULL_HANDLE)) {
        return fail("frame generation needs depth and motion, the client's depth, or FSR 3.1's dilated scene");
    }
    const std::uint32_t stride = from_camera && inputs.half_size_motion ? 2 : 1;
    const VkExtent2D render{(inputs.render.width + stride - 1) / stride, (inputs.render.height + stride - 1) / stride};
    if (const Shape shape{render, display, inputs.color_format, dilates, from_camera, inputs.scatter_motion};
        !(shape == shape_)) {
        NIGHTCAP_TRY_VOID(Resize(commands, shape));
    }
    FreeRetired(false);
    const bool fills = !inputs.discard;
    if (fills && inputs.output == VK_NULL_HANDLE && output_.image == VK_NULL_HANDLE) {
        NIGHTCAP_TRY_VOID(MakeOutput(commands));
    }
    const Slot slot = NextSlot();
    const bool reset = inputs.camera.reset || !valid_;
    // The finest flow level searched; its vectors are in that level's pixels.
    const std::size_t finest = inputs.coarse_flow ? 1 : 0;
    flow_frame_ = reset ? 0 : flow_frame_ + 1;

    const float tan_half_x = inputs.camera.tan_half_fov_x;
    FiConstants fi{};
    fi.render[0] = fi.max_render[0] = static_cast<std::int32_t>(render.width);
    fi.render[1] = fi.max_render[1] = static_cast<std::int32_t>(render.height);
    fi.display[0] = fi.upscaler_target[0] = fi.rect_size[0] = static_cast<std::int32_t>(display.width);
    fi.display[1] = fi.upscaler_target[1] = fi.rect_size[1] = static_cast<std::int32_t>(display.height);
    fi.display_rcp[0] = 1.0F / static_cast<float>(display.width);
    fi.display_rcp[1] = 1.0F / static_cast<float>(display.height);
    fi.flow_scale[0] = static_cast<float>(1U << finest) / static_cast<float>(display.width);
    fi.flow_scale[1] = static_cast<float>(1U << finest) / static_cast<float>(display.height);
    fi.camera_near = ffx::kNear;
    fi.camera_far = FLT_MAX;
    fi.reset = reset ? 1 : 0;
    fi.hudless_attached = inputs.presented != VK_NULL_HANDLE ? 1 : 0;
    const std::array<float, 4> to_view = ffx::DeviceToViewDepth(tan_half_x, render);
    std::memcpy(fi.device_to_view_depth, to_view.data(), sizeof fi.device_to_view_depth);
    fi.distortion_size[0] = fi.distortion_size[1] = 1;
    fi.flow_block_size = kBlockSize;
    fi.tan_half_fov = tan_half_x;
    fi.jitter[0] = inputs.camera.jitter[0];
    fi.jitter[1] = inputs.camera.jitter[1];
    // Ours are in UV units already, as FSR 3.1 takes them.
    fi.motion_vector_scale[0] = fi.motion_vector_scale[1] = 1.0F;
    char* const mapped = static_cast<char*>(slot.mapped);
    std::memcpy(mapped + kFiAt, &fi, sizeof fi);

    const ffx::Spd render_tiles = ffx::SpdSetup(render);
    const ffx::Spd display_tiles = ffx::SpdSetup(display);
    const PyramidConstants game_pyramid{render_tiles.mips, render_tiles.groups_x * render_tiles.groups_y, {0, 0}};
    const PyramidConstants inpainting_pyramid{
        display_tiles.mips, display_tiles.groups_x * display_tiles.groups_y, {0, 0}};
    std::memcpy(mapped + kGamePyramidAt, &game_pyramid, sizeof game_pyramid);
    std::memcpy(mapped + kInpaintingPyramidAt, &inpainting_pyramid, sizeof inpainting_pyramid);
    for (std::uint32_t level = 0; level < kFlowLevels; ++level) {
        FlowConstants flow{};
        flow.luma[0] = static_cast<std::int32_t>(display.width);
        flow.luma[1] = static_cast<std::int32_t>(display.height);
        flow.level = level;
        flow.level_count = kFlowLevels;
        flow.frame_index = flow_frame_;
        std::memcpy(mapped + kFlowAt + level * kBlock, &flow, sizeof flow);
    }

    std::array<VkDescriptorSet, kPasses> sets{};
    std::array<std::array<VkDescriptorSet, 3>, kFlowLevels> level_sets{};
    for (std::size_t i = 0; i < kPasses; ++i) {
        if (i == kOfSearch || i == kOfFilter || i == kOfScale) continue;
        if (i == kFiReconstructAndDilate && !dilates) continue;
        if (i == kResolveDepthMultisampled) continue;
        if ((i == kResolveDepth || i == kMotionFromCamera) && !from_camera) continue;
        const bool scatter = i == kFiReconstructPreviousDepth || i == kFiGameMotion;
        const bool gather = i == kMotionTiles || i == kGameMotionGather;
        if ((scatter && !inputs.scatter_motion) || (gather && inputs.scatter_motion)) continue;
        NIGHTCAP_TRY(set, Allocate(slot.pool, stages_[i].set));
        sets[i] = set;
    }
    for (std::size_t level = 0; level < kFlowLevels; ++level) {
        for (std::size_t k = 0; k < (level > 0 ? 3U : 2U); ++k) {
            NIGHTCAP_TRY(set, Allocate(slot.pool, stages_[kOfSearch + k].set));
            level_sets[level][k] = set;
        }
    }

    const VkImageView raw_depth = from_camera ? camera_depth_.view : inputs.depth;
    const VkImageView raw_motion = from_camera ? camera_motion_.view : inputs.motion;
    if (from_camera) {
        const VkDescriptorSet resolve = sets[kResolveDepth];
        const VkDescriptorSet moved = sets[kMotionFromCamera];
        parts::Writes writes;
        writes.Sampled(resolve, 0, nearest(), inputs.scene_depth, inputs.scene_depth_layout)
            .Storage(resolve, 1, camera_depth_.view)
            .Sampled(moved, 0, nearest(), camera_depth_.view, VK_IMAGE_LAYOUT_GENERAL)
            .Storage(moved, 1, camera_motion_.view);
        writes.Send(device_.device());
        if (inputs.step) inputs.step("fg depth from camera");
        parts::Barrier(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
        // Both resolve stages share one set layout, so the set fits either pipeline.
        const Stage& resolver = stages_[inputs.scene_depth_samples > 1 ? kResolveDepthMultisampled : kResolveDepth];
        const ResolvePush resolve_push{{render.width, render.height}, stride};
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, resolver.pipeline);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, resolver.layout, 0, 1, &resolve, 0, nullptr);
        vkCmdPushConstants(commands, resolver.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof resolve_push,
                           &resolve_push);
        vkCmdDispatch(commands, parts::Groups(render.width), parts::Groups(render.height), 1);
        parts::Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
        CameraMotionPush motion_push{};
        std::memcpy(motion_push.clip_to_previous, inputs.camera.clip_to_previous_columns.data(),
                    sizeof motion_push.clip_to_previous);
        motion_push.render[0] = render.width;
        motion_push.render[1] = render.height;
        const Stage& mover = stages_[kMotionFromCamera];
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, mover.pipeline);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, mover.layout, 0, 1, &moved, 0, nullptr);
        vkCmdPushConstants(commands, mover.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof motion_push, &motion_push);
        vkCmdDispatch(commands, parts::Groups(render.width), parts::Groups(render.height), 1);
    }

    const VkBuffer params = PassHost::params();
    const auto fi_cb = [&](parts::Writes& writes, VkDescriptorSet set, std::uint32_t binding) {
        writes.Buffer(set, binding, params, slot.offset + kFiAt, sizeof(FiConstants));
    };
    const auto flow_cb = [&](parts::Writes& writes, VkDescriptorSet set, std::uint32_t binding, std::size_t level) {
        writes.Buffer(set, binding, params, slot.offset + kFlowAt + level * kBlock, sizeof(FlowConstants));
    };
    const auto counters = [&](parts::Writes& writes, VkDescriptorSet set, std::uint32_t binding) {
        writes.Buffer(set, binding, counters_, 0, VK_WHOLE_SIZE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
    };

    // Optical flow, the SDK's ping-pong: this frame's luma is A, last frame's B.
    const Image& luma = flow_input_[odd_ ? 1 : 0];
    const Image& previous_luma = flow_input_[odd_ ? 0 : 1];
    {
        parts::Writes writes;
        const VkDescriptorSet prepare = sets[kOfPrepareLuma];
        writes.Texture(prepare, 0, inputs.color, inputs.color_layout).Storage(prepare, 1, Level(luma, 0));
        flow_cb(writes, prepare, 2, 0);
        for (std::uint32_t level = 0; level < kFlowLevels; ++level) {
            writes.Storage(sets[kOfLumaPyramid], level, Level(luma, level));
        }
        const VkDescriptorSet histogram = sets[kOfSceneHistogram];
        writes.Texture(histogram, 0, Level(luma, 0)).Storage(histogram, 1, scene_histogram_.view);
        flow_cb(writes, histogram, 2, 0);
        const VkDescriptorSet divergence = sets[kOfSceneDivergence];
        writes.Storage(divergence, 0, scene_histogram_.view)
            .Storage(divergence, 1, scene_previous_histogram_.view)
            .Storage(divergence, 2, scene_temp_.view)
            .Storage(divergence, 3, scene_change_.view);
        writes.Send(device_.device());
    }
    for (std::size_t level = 0; level < kFlowLevels; ++level) {
        const bool swapped = odd_ != ((level & 1) != 0);
        const auto& a = flow_[swapped ? 1 : 0];
        const auto& b = flow_[swapped ? 0 : 1];
        parts::Writes writes;
        const VkDescriptorSet search = level_sets[level][0];
        writes.Texture(search, 0, Level(luma, level))
            .Texture(search, 1, Level(previous_luma, level))
            .Storage(search, 2, a[level].view)
            .Storage(search, 3, scene_change_.view);
        flow_cb(writes, search, 4, level);
        const VkDescriptorSet filter = level_sets[level][1];
        writes.Texture(filter, 0, a[level].view).Storage(filter, 1, level == 0 ? flow_vector_.view : b[level].view);
        if (level > 0) {
            const VkDescriptorSet scale = level_sets[level][2];
            writes.Texture(scale, 0, Level(luma, level))
                .Texture(scale, 1, Level(previous_luma, level))
                .Texture(scale, 2, b[level].view)
                .Storage(scale, 3, b[level - 1].view)
                .Storage(scale, 4, scene_change_.view);
            flow_cb(writes, scale, 5, level);
        }
        writes.Send(device_.device());
    }

    const VkImageView dilated_depth = dilates ? dilated_depth_.view : inputs.dilated->depth;
    const VkImageView dilated_motion = dilates ? dilated_motion_.view : inputs.dilated->motion;
    const VkImageView previous_depth = dilates ? previous_depth_.view : inputs.dilated->previous_depth;
    const VkImageView color = inputs.color;
    const VkImageLayout color_layout = inputs.color_layout;
    const VkImageView previous = previous_color_.view;
    const VkSampler linear = PassHost::linear();
    {
        parts::Writes writes;
        const VkDescriptorSet setup = sets[kFiSetup];
        writes.Texture(setup, 0, scene_change_.view)
            .Storage(setup, 1, game_motion_x_.view)
            .Storage(setup, 2, game_motion_y_.view)
            .Storage(setup, 3, flow_motion_x_.view)
            .Storage(setup, 4, flow_motion_y_.view)
            .Storage(setup, 5, disocclusion_.view);
        counters(writes, setup, 6);
        fi_cb(writes, setup, 7);
        if (dilates) {
            const VkDescriptorSet dilate = sets[kFiReconstructAndDilate];
            writes.Texture(dilate, 0, raw_motion)
                .Texture(dilate, 1, raw_depth)
                .Storage(dilate, 2, previous_depth_.view)
                .Storage(dilate, 3, dilated_motion_.view)
                .Storage(dilate, 4, dilated_depth_.view);
            fi_cb(writes, dilate, 5);
        }
        if (inputs.scatter_motion) {
            const VkDescriptorSet depth = sets[kFiReconstructPreviousDepth];
            writes.Texture(depth, 0, dilated_motion)
                .Texture(depth, 1, dilated_depth)
                .Texture(depth, 3, distortion_.view)
                .Storage(depth, 4, interpolated_depth_.view)
                .Sampler(depth, kLinearBinding, linear);
            fi_cb(writes, depth, 5);
            const VkDescriptorSet game = sets[kFiGameMotion];
            writes.Texture(game, 0, dilated_motion)
                .Texture(game, 1, dilated_depth)
                .Texture(game, 2, previous)
                .Texture(game, 3, color, color_layout)
                .Texture(game, 4, distortion_.view)
                .Storage(game, 5, game_motion_x_.view)
                .Storage(game, 6, game_motion_y_.view)
                .Sampler(game, kLinearBinding, linear);
            fi_cb(writes, game, 7);
        } else {
            const VkDescriptorSet gather = sets[kGameMotionGather];
            writes.Texture(gather, 0, dilated_motion)
                .Texture(gather, 1, dilated_depth)
                .Texture(gather, 2, previous)
                .Texture(gather, 3, color, color_layout)
                .Storage(gather, 5, game_motion_x_.view)
                .Storage(gather, 6, game_motion_y_.view)
                .Storage(gather, 8, interpolated_depth_.view)
                .Texture(gather, 9, motion_tiles_.view)
                .Sampler(gather, kLinearBinding, linear);
            fi_cb(writes, gather, 7);
            const VkDescriptorSet tiles = sets[kMotionTiles];
            writes.Texture(tiles, 0, dilated_motion).Storage(tiles, 1, motion_tiles_.view);
        }
        const VkDescriptorSet game_pyramid_set = sets[kFiGameMotionPyramid];
        writes.Texture(game_pyramid_set, 0, game_motion_x_.view).Texture(game_pyramid_set, 1, game_motion_y_.view);
        counters(writes, game_pyramid_set, 2);
        for (std::uint32_t mip = 0; mip < 12; ++mip) {
            writes.Storage(game_pyramid_set, 3 + mip, Level(inpainting_pyramid_, mip));
        }
        fi_cb(writes, game_pyramid_set, 16);
        writes.Buffer(game_pyramid_set, 17, params, slot.offset + kGamePyramidAt, sizeof(PyramidConstants));
        writes.Send(device_.device());
    }
    {
        parts::Writes writes;
        const VkDescriptorSet flow = sets[kFiFlowMotion];
        // A level above 0 filters into its own image, the one its search did not write.
        const bool swapped = odd_ != ((finest & 1) != 0);
        writes.Texture(flow, 0, finest == 0 ? flow_vector_.view : flow_[swapped ? 0 : 1][finest].view)
            .Texture(flow, 3, previous)
            .Texture(flow, 4, color, color_layout)
            .Storage(flow, 6, flow_motion_x_.view)
            .Storage(flow, 7, flow_motion_y_.view)
            .Sampler(flow, kLinearBinding, linear);
        fi_cb(writes, flow, 8);
        const VkDescriptorSet disocclusion = sets[kFiDisocclusion];
        writes.Texture(disocclusion, 0, game_motion_x_.view)
            .Texture(disocclusion, 1, game_motion_y_.view)
            .Texture(disocclusion, 2, previous_depth)
            .Texture(disocclusion, 3, dilated_depth)
            .Texture(disocclusion, 4, interpolated_depth_.view)
            .Texture(disocclusion, 5, inpainting_pyramid_.view)
            .Texture(disocclusion, 6, distortion_.view)
            .Storage(disocclusion, 7, disocclusion_.view)
            .Sampler(disocclusion, kLinearBinding, linear);
        fi_cb(writes, disocclusion, 8);
        if (fills) {
            const VkImageView output = inputs.output != VK_NULL_HANDLE ? inputs.output : output_.view;
            const VkDescriptorSet interpolate = sets[kFiInterpolate];
            writes.Texture(interpolate, 0, game_motion_x_.view)
                .Texture(interpolate, 1, game_motion_y_.view)
                .Texture(interpolate, 2, flow_motion_x_.view)
                .Texture(interpolate, 3, flow_motion_y_.view)
                .Texture(interpolate, 4, previous)
                .Texture(interpolate, 5, color, color_layout)
                .Texture(interpolate, 6, disocclusion_.view)
                .Texture(interpolate, 7, inpainting_pyramid_.view)
                .Storage(interpolate, 9, output)
                .Sampler(interpolate, kLinearBinding, linear);
            counters(writes, interpolate, 8);
            fi_cb(writes, interpolate, 10);
            const VkDescriptorSet pyramid = sets[kFiInpaintingPyramid];
            writes.Texture(pyramid, 0, output);
            counters(writes, pyramid, 1);
            for (std::uint32_t mip = 0; mip < 12; ++mip) {
                writes.Storage(pyramid, 2 + mip, Level(inpainting_pyramid_, mip));
            }
            fi_cb(writes, pyramid, 15);
            writes.Buffer(pyramid, 16, params, slot.offset + kInpaintingPyramidAt, sizeof(PyramidConstants));
            const VkDescriptorSet inpaint = sets[kFiInpaint];
            writes.Texture(inpaint, 0, scene_change_.view)
                .Texture(inpaint, 1, inpainting_pyramid_.view)
                .Texture(inpaint, 2, inputs.presented != VK_NULL_HANDLE ? inputs.presented : color,
                         inputs.presented != VK_NULL_HANDLE ? inputs.presented_layout : color_layout)
                .Texture(inpaint, 3, color, color_layout)
                .Storage(inpaint, 7, output);
            fi_cb(writes, inpaint, 8);
        }
        writes.Send(device_.device());
    }

    // The SDK's clears: on a reset optical flow's history; each frame the
    // depth it reconstructs, to the far plane.
    const auto step = [&](const char* name) {
        if (inputs.step) inputs.step(name);
    };
    step("fg clears");
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
    const VkClearColorValue zero{};
    if (reset) {
        for (const Image* image :
             {&scene_temp_, &scene_change_, &scene_histogram_, &scene_previous_histogram_, &flow_input_[0],
              &flow_input_[1]}) {
            Clear(commands, image->image, zero);
        }
    }
    if (dilates) Clear(commands, previous_depth_.image, FarDepth());
    if (!reset) Clear(commands, interpolated_depth_.image, FarDepth());
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);

    const auto eights = [](std::uint32_t size) { return parts::Groups(size, 8); };
    if (dilates) {
        step("fg dilate");
        Dispatch(commands, kFiReconstructAndDilate, sets[kFiReconstructAndDilate], eights(render.width),
                 eights(render.height));
    }
    step("of luma");
    Dispatch(commands, kOfPrepareLuma, sets[kOfPrepareLuma], parts::Groups((display.width + 1) / 2, 16),
             parts::Groups((display.height + 1) / 2, 16));
    Dispatch(commands, kOfLumaPyramid, sets[kOfLumaPyramid], display_tiles.groups_x, display_tiles.groups_y);
    step("of scene change");
    Dispatch(commands, kOfSceneHistogram, sets[kOfSceneHistogram], parts::Groups(display.width / 4 / kStrata, 32), 16,
             kStrata * kStrata);
    Dispatch(commands, kOfSceneDivergence, sets[kOfSceneDivergence], kStrata * kStrata, 3);
    step("of levels");
    const std::array<VkExtent2D, 7> flow_sizes = FlowSizes(display);
    for (std::size_t level = kFlowLevels; level-- > finest;) {
        const std::uint32_t luma_width = std::max(display.width >> level, 1U);
        const std::uint32_t luma_height = std::max(display.height >> level, 1U);
        Dispatch(commands, kOfSearch, level_sets[level][0], parts::Groups(parts::Groups(luma_width, 4) * 16, 64),
                 parts::Groups(luma_height, 16));
        Dispatch(commands, kOfFilter, level_sets[level][1], parts::Groups(flow_sizes[level].width, 16),
                 parts::Groups(flow_sizes[level].height, 4));
        if (level > finest) {
            Dispatch(commands, kOfScale, level_sets[level][2], parts::Groups(flow_sizes[level - 1].width, 4),
                     parts::Groups(flow_sizes[level - 1].height, 4));
        }
    }

    step("fi setup");
    Dispatch(commands, kFiSetup, sets[kFiSetup], eights(render.width), eights(render.height));
    if (!reset) {
        step("fi game motion");
        if (inputs.scatter_motion) {
            Dispatch(commands, kFiReconstructPreviousDepth, sets[kFiReconstructPreviousDepth], eights(render.width),
                     eights(render.height));
            Dispatch(commands, kFiGameMotion, sets[kFiGameMotion], eights(render.width), eights(render.height));
        } else {
            Dispatch(commands, kMotionTiles, sets[kMotionTiles], parts::Groups(render.width, kMotionTile),
                     parts::Groups(render.height, kMotionTile));
            Dispatch(commands, kGameMotionGather, sets[kGameMotionGather], eights(render.width), eights(render.height));
        }
        Dispatch(commands, kFiGameMotionPyramid, sets[kFiGameMotionPyramid], render_tiles.groups_x,
                 render_tiles.groups_y);
        step("fi flow motion");
        const auto flow_groups = [](std::uint32_t size) {
            return static_cast<std::uint32_t>(static_cast<float>(size) / static_cast<float>(kBlockSize) + 7.0F) / 8;
        };
        Dispatch(commands, kFiFlowMotion, sets[kFiFlowMotion], flow_groups(display.width >> finest),
                 flow_groups(display.height >> finest));
        step("fi disocclusion");
        Dispatch(commands, kFiDisocclusion, sets[kFiDisocclusion], eights(render.width), eights(render.height));
    }
    if (fills) {
        step("fi interpolate");
        Dispatch(commands, kFiInterpolate, sets[kFiInterpolate], eights(display.width), eights(display.height));
        step("fi inpaint");
        Dispatch(commands, kFiInpaintingPyramid, sets[kFiInpaintingPyramid], display_tiles.groups_x,
                 display_tiles.groups_y);
        Dispatch(commands, kFiInpaint, sets[kFiInpaint], eights(display.width), eights(display.height));
    }

    // This frame becomes the next one's previous, once every pass read it.
    step("fg copy");
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
    VkImageCopy region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.dstSubresource = region.srcSubresource;
    region.extent = {display.width, display.height, 1};
    vkCmdCopyImage(commands, inputs.color_image, color_layout, previous_color_.image, VK_IMAGE_LAYOUT_GENERAL, 1,
                   &region);
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                   VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
    odd_ = !odd_;
    valid_ = true;
    return {};
}

}  // namespace nightcap::upscale
