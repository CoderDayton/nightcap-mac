// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/upscaler.h"

#include <vk_mem_alloc.h>

#include <cstdio>
#include <utility>

#include "nightcap/upscale/fsr3.h"
#include "nightcap/upscale/sgsr2.h"
#include "nightcap/upscale/taa.h"
#include "shaders.inc"
#include "vulkan_parts.h"

namespace nightcap::upscale {

using graphics::VulkanFail;

namespace {

constexpr parts::Binding kDepthBindings[] = {
    {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER}, {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE}};

struct DepthPush {
    std::uint32_t render[2];
};

}  // namespace

Result<std::unique_ptr<Upscaler>> Upscaler::Create(UpscalerKind kind, const graphics::VulkanDevice& device,
                                                   std::mutex& queue_lock) {
    if (kind == UpscalerKind::kFsr3) {
        NIGHTCAP_TRY(made, Fsr3::Create(device, queue_lock));
        return std::unique_ptr<Upscaler>(std::move(made));
    }
    if (kind == UpscalerKind::kTaa) {
        NIGHTCAP_TRY(made, Taa::Create(device, queue_lock));
        return std::unique_ptr<Upscaler>(std::move(made));
    }
    NIGHTCAP_TRY(made, Sgsr2::Create(device, queue_lock));
    return std::unique_ptr<Upscaler>(std::move(made));
}

Result<void> Upscaler::Init(std::span<const VkDescriptorPoolSize> pool_sizes, std::uint32_t sets) {
    const VkDevice device = device_.device();
    NIGHTCAP_TRY(linear, parts::Sampler(device, VK_FILTER_LINEAR));
    linear_ = linear;
    NIGHTCAP_TRY(nearest, parts::Sampler(device, VK_FILTER_NEAREST));
    nearest_ = nearest;
    NIGHTCAP_TRY(depth_layout, parts::SetLayout(device, kDepthBindings, VK_SHADER_STAGE_COMPUTE_BIT));
    depth_layout_ = depth_layout;
    NIGHTCAP_TRY(depth_pipeline_layout,
                 parts::PipelineLayout(device, depth_layout_, sizeof(DepthPush), VK_SHADER_STAGE_COMPUTE_BIT));
    depth_pipeline_layout_ = depth_pipeline_layout;
    NIGHTCAP_TRY(depth_single, parts::Compute(device, depth_pipeline_layout_, kDepthResolve));
    depth_single_ = depth_single;
    NIGHTCAP_TRY(depth_multisampled, parts::Compute(device, depth_pipeline_layout_, kDepthResolveMultisampled));
    depth_multisampled_ = depth_multisampled;
    NIGHTCAP_TRY(sharpener, Sharpener::Create(device_));
    sharpener_ = std::move(sharpener);

    VkBufferCreateInfo buffer{};
    buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer.size = kSlots * kSlotBytes;
    buffer.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    VmaAllocationCreateInfo host{};
    host.usage = VMA_MEMORY_USAGE_AUTO;
    host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    host.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VmaAllocationInfo mapped{};
    if (const VkResult result =
            vmaCreateBuffer(device_.allocator(), &buffer, &host, &params_, &params_memory_, &mapped);
        result != VK_SUCCESS) {
        return VulkanFail("vmaCreateBuffer", result);
    }
    params_mapped_ = mapped.pMappedData;

    // The depth resolve's set joins the subclass's.
    std::vector<VkDescriptorPoolSize> sizes(pool_sizes.begin(), pool_sizes.end());
    sizes.push_back({VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1});
    sizes.push_back({VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1});
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = sets + 1;
    pool.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
    pool.pPoolSizes = sizes.data();
    pools_.resize(kSlots);
    for (VkDescriptorPool& made : pools_) {
        if (const VkResult result = vkCreateDescriptorPool(device, &pool, nullptr, &made); result != VK_SUCCESS) {
            return VulkanFail("vkCreateDescriptorPool", result);
        }
    }
    return {};
}

void Upscaler::WaitIdle() {
    const std::lock_guard guard(queue_lock_);
    vkQueueWaitIdle(device_.queue());
}

Upscaler::~Upscaler() {
    const VkDevice device = device_.device();
    WaitIdle();
    for (Image* image : {&depth_[0], &depth_[1], &output_}) Destroy(*image);
    FreeRetired(true);
    for (const VkDescriptorPool pool : pools_) {
        if (pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(device, pool, nullptr);
    }
    if (params_ != VK_NULL_HANDLE) vmaDestroyBuffer(device_.allocator(), params_, params_memory_);
    sharpener_.reset();
    for (const VkPipeline pipeline : {depth_single_, depth_multisampled_}) {
        if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(device, pipeline, nullptr);
    }
    if (depth_pipeline_layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, depth_pipeline_layout_, nullptr);
    if (depth_layout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, depth_layout_, nullptr);
    for (const VkSampler sampler : {linear_, nearest_}) {
        if (sampler != VK_NULL_HANDLE) vkDestroySampler(device, sampler, nullptr);
    }
}

Result<Upscaler::Image> Upscaler::MakeImage(VkExtent2D size, VkFormat format, VkImageUsageFlags usage,
                                            std::uint32_t levels) {
    Image out;
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {size.width, size.height, 1};
    info.mipLevels = levels;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VmaAllocationInfo made{};
    if (const VkResult result = vmaCreateImage(device_.allocator(), &info, &allocation, &out.image, &out.memory, &made);
        result != VK_SUCCESS) {
        return VulkanFail("vmaCreateImage", result);
    }
    bytes_ += made.size;
    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = out.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
    if (const VkResult result = vkCreateImageView(device_.device(), &view, nullptr, &out.view); result != VK_SUCCESS) {
        Destroy(out);
        return VulkanFail("vkCreateImageView", result);
    }
    for (std::uint32_t level = 0; levels > 1 && level < levels; ++level) {
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, 1, 0, 1};
        VkImageView one = VK_NULL_HANDLE;
        if (const VkResult result = vkCreateImageView(device_.device(), &view, nullptr, &one); result != VK_SUCCESS) {
            Destroy(out);
            return VulkanFail("vkCreateImageView", result);
        }
        out.levels.push_back(one);
    }
    return out;
}

void Upscaler::Destroy(Image& image) {
    for (const VkImageView level : image.levels) vkDestroyImageView(device_.device(), level, nullptr);
    if (image.view != VK_NULL_HANDLE) vkDestroyImageView(device_.device(), image.view, nullptr);
    if (image.image != VK_NULL_HANDLE) vmaDestroyImage(device_.allocator(), image.image, image.memory);
    image = {};
}

Result<VkDescriptorSet> Upscaler::Allocate(VkDescriptorPool pool, VkDescriptorSetLayout layout) {
    VkDescriptorSetAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = pool;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (const VkResult result = vkAllocateDescriptorSets(device_.device(), &allocate, &set); result != VK_SUCCESS) {
        return VulkanFail("vkAllocateDescriptorSets", result);
    }
    return set;
}

std::vector<Upscaler::Image*> Upscaler::AllImages() {
    std::vector<Image*> out{&depth_[0], &depth_[1], &output_};
    for (Image* image : Images()) out.push_back(image);
    return out;
}

void Upscaler::FreeRetired(bool all) {
    std::erase_if(retired_, [&](Retired& retired) {
        if (!all && frame_ < retired.frame + kSlots) return false;
        for (Image& image : retired.images) Destroy(image);
        return true;
    });
}

Result<void> Upscaler::Resize(VkCommandBuffer commands, VkExtent2D render, VkExtent2D display) {
    // Buffers recorded earlier, submitted or not yet, may still read these.
    Retired retired{{}, frame_};
    for (Image* image : AllImages()) {
        if (image->image != VK_NULL_HANDLE) retired.images.push_back(std::exchange(*image, {}));
    }
    if (!retired.images.empty()) retired_.push_back(std::move(retired));
    bytes_ = 0;
    render_ = {};
    display_ = {};
    valid_ = false;
    for (Image& depth : depth_) {
        NIGHTCAP_TRY(made, MakeImage(render, VK_FORMAT_R32_SFLOAT, kReadWrite));
        depth = made;
    }
    if (UsesOutput()) {
        NIGHTCAP_TRY(output, MakeImage(display, VK_FORMAT_R16G16B16A16_SFLOAT, kReadWrite));
        output_ = output;
    }
    NIGHTCAP_TRY_VOID(MakeImages(render, display));
    std::vector<VkImage> images;
    for (Image* image : AllImages()) {
        if (image->image != VK_NULL_HANDLE) images.push_back(image->image);
    }
    parts::ToGeneral(commands, images);
    Prepare(commands);
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
    render_ = render;
    display_ = display;
    std::fprintf(stderr, "[upscale] %s %ux%u -> %ux%u, %.1f MiB of images\n", name(), render.width, render.height,
                 display.width, display.height, static_cast<double>(bytes_) / (1024.0 * 1024.0));
    return {};
}

Result<void> Upscaler::Record(VkCommandBuffer commands, const SceneInputs& inputs) {
    if (inputs.render.width == 0 || inputs.render.height == 0 || inputs.display.width == 0 ||
        inputs.display.height == 0) {
        return fail(std::string(name()) + " needs a scene and a display size");
    }
    if (inputs.render.width != render_.width || inputs.render.height != render_.height ||
        inputs.display.width != display_.width || inputs.display.height != display_.height) {
        NIGHTCAP_TRY_VOID(Resize(commands, inputs.render, inputs.display));
    }
    FreeRetired(false);
    Frame frame;
    frame.slot = frame_++ % kSlots;
    frame.pool = pools_[frame.slot];
    frame.offset = frame.slot * kSlotBytes;
    frame.mapped = static_cast<char*>(params_mapped_) + frame.offset;
    frame.depth = depth_[depth_at_].view;
    frame.previous_depth = depth_[depth_at_ ^ 1].view;
    frame.reset = inputs.camera.reset || !valid_;
    vkResetDescriptorPool(device_.device(), frame.pool, 0);

    // The previous frame's draw read the output and history this frame writes.
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
    if (!ConvertsDepth(inputs)) {
        NIGHTCAP_TRY(depth_set, Allocate(frame.pool, depth_layout_));
        parts::Writes writes;
        writes.Sampled(depth_set, 0, nearest_, inputs.depth, inputs.depth_layout).Storage(depth_set, 1, frame.depth);
        writes.Send(device_.device());
        if (inputs.step) inputs.step("depth");
        const DepthPush push{{render_.width, render_.height}};
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE,
                          inputs.depth_samples > 1 ? depth_multisampled_ : depth_single_);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, depth_pipeline_layout_, 0, 1, &depth_set, 0,
                                nullptr);
        vkCmdPushConstants(commands, depth_pipeline_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
        vkCmdDispatch(commands, parts::Groups(render_.width), parts::Groups(render_.height), 1);
        parts::Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
    }

    NIGHTCAP_TRY_VOID(RecordPasses(commands, inputs, frame));
    parts::Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    depth_at_ ^= 1;
    valid_ = true;
    return {};
}

Result<void> Upscaler::Draw(VkCommandBuffer commands, const DrawTarget& target, const VkViewport& viewport,
                            const VkRect2D& scissor) {
    if (!valid_) return fail(std::string(name()) + " has nothing to draw yet");
    return sharpener_->Draw(commands, Shown(), VK_IMAGE_LAYOUT_GENERAL, display_, target, viewport, scissor);
}

}  // namespace nightcap::upscale
