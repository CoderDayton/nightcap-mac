// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/fsr3.h"
#include "nightcap/upscale/upscaler.h"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>
#include <vk_mem_alloc.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace nightcap::upscale {
namespace {

constexpr VkExtent2D kRender{64, 32};
constexpr VkExtent2D kDisplay{128, 64};

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation memory = nullptr;
};

// Needs the GPU, so it runs only with NIGHTCAP_SDL_TEST=1.
class Sgsr2Test : public ::testing::Test {
protected:
    void SetUp() override {
        if (std::getenv("NIGHTCAP_SDL_TEST") == nullptr) GTEST_SKIP() << "set NIGHTCAP_SDL_TEST=1 to use the GPU";
        ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
        sdl_ = true;
        auto device = graphics::VulkanDevice::Create();
        ASSERT_TRUE(device) << device.error().message;
        device_ = std::move(*device);
        VkCommandPoolCreateInfo pool{};
        pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool.queueFamilyIndex = device_->queue_family();
        ASSERT_EQ(vkCreateCommandPool(device_->device(), &pool, nullptr, &pool_), VK_SUCCESS);
    }
    void TearDown() override {
        if (device_ != nullptr) {
            vkDeviceWaitIdle(device_->device());
            for (Image& image : images_) {
                vkDestroyImageView(device_->device(), image.view, nullptr);
                vmaDestroyImage(device_->allocator(), image.image, image.memory);
            }
            if (readback_ != VK_NULL_HANDLE) vmaDestroyBuffer(device_->allocator(), readback_, readback_memory_);
            vkDestroyCommandPool(device_->device(), pool_, nullptr);
        }
        device_.reset();
        if (sdl_) SDL_Quit();
    }

    Image Make(VkExtent2D size, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect,
               VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT) {
        VkImageCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {size.width, size.height, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = samples;
        info.usage = usage;
        VmaAllocationCreateInfo allocation{};
        allocation.usage = VMA_MEMORY_USAGE_AUTO;
        Image out;
        EXPECT_EQ(vmaCreateImage(device_->allocator(), &info, &allocation, &out.image, &out.memory, nullptr),
                  VK_SUCCESS);
        VkImageViewCreateInfo view{};
        view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view.image = out.image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = format;
        view.subresourceRange = {aspect, 0, 1, 0, 1};
        EXPECT_EQ(vkCreateImageView(device_->device(), &view, nullptr, &out.view), VK_SUCCESS);
        images_.push_back(out);
        return out;
    }

    void Run(const std::function<void(VkCommandBuffer)>& record) {
        VkCommandBufferAllocateInfo allocate{};
        allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocate.commandPool = pool_;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        ASSERT_EQ(vkAllocateCommandBuffers(device_->device(), &allocate, &commands), VK_SUCCESS);
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(commands, &begin);
        record(commands);
        vkEndCommandBuffer(commands);
        VkSubmitInfo submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commands;
        {
            const std::lock_guard guard(queue_lock_);
            ASSERT_EQ(vkQueueSubmit(device_->queue(), 1, &submit, VK_NULL_HANDLE), VK_SUCCESS);
            vkQueueWaitIdle(device_->queue());
        }
        vkFreeCommandBuffers(device_->device(), pool_, 1, &commands);
    }

    static void Layout(VkCommandBuffer commands, VkImage image, VkImageAspectFlags aspect, VkImageLayout from,
                       VkImageLayout to) {
        VkImageMemoryBarrier2 barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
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

    std::unique_ptr<graphics::VulkanDevice> device_;
    std::mutex queue_lock_;
    VkCommandPool pool_ = VK_NULL_HANDLE;
    std::vector<Image> images_;
    VkBuffer readback_ = VK_NULL_HANDLE;
    VmaAllocation readback_memory_ = nullptr;
    bool sdl_ = false;
};

// The 3D world at full size takes the top-left corner of a larger target:
// SA-RCAS must read only that corner, and sharpen its edge where it lies.
TEST_F(Sgsr2Test, SharpensOnlyTheUsedCornerOfAPicture) {
    constexpr VkExtent2D kPicture{128, 64};
    constexpr VkExtent2D kUsed{96, 48};
    constexpr std::uint8_t kDark = 64, kLight = 192;
    const Image picture = Make(kPicture, VK_FORMAT_R8G8B8A8_UNORM,
                               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    const Image target =
        Make(kUsed, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
             VK_IMAGE_ASPECT_COLOR_BIT);
    VkBufferCreateInfo buffer{};
    buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer.size = std::size_t{kPicture.width} * kPicture.height * 4;
    buffer.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo host{};
    host.usage = VMA_MEMORY_USAGE_AUTO;
    host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo mapped{};
    ASSERT_EQ(vmaCreateBuffer(device_->allocator(), &buffer, &host, &readback_, &readback_memory_, &mapped),
              VK_SUCCESS);
    // Dark left, light right inside the corner; red outside it.
    auto* bytes = static_cast<std::uint8_t*>(mapped.pMappedData);
    for (std::uint32_t y = 0; y < kPicture.height; ++y) {
        for (std::uint32_t x = 0; x < kPicture.width; ++x) {
            std::uint8_t* pixel = bytes + (std::size_t{y} * kPicture.width + x) * 4;
            const bool used = x < kUsed.width && y < kUsed.height;
            const std::uint8_t grey = x < kUsed.width / 2 ? kDark : kLight;
            pixel[0] = used ? grey : 255;
            pixel[1] = used ? grey : 0;
            pixel[2] = used ? grey : 0;
            pixel[3] = 255;
        }
    }
    vmaFlushAllocation(device_->allocator(), readback_memory_, 0, VK_WHOLE_SIZE);
    Run([&](VkCommandBuffer commands) {
        Layout(commands, picture.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {kPicture.width, kPicture.height, 1};
        vkCmdCopyBufferToImage(commands, readback_, picture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        Layout(commands, picture.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    });

    auto sharpener = Sharpener::Create(*device_);
    ASSERT_TRUE(sharpener) << sharpener.error().message;
    const auto draw_at = [&](float sharpness) {
        Run([&](VkCommandBuffer commands) {
            Layout(commands, target.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            VkRenderingAttachmentInfo attachment{};
            attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            attachment.imageView = target.view;
            attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo rendering{};
            rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            rendering.renderArea.extent = kUsed;
            rendering.layerCount = 1;
            rendering.colorAttachmentCount = 1;
            rendering.pColorAttachments = &attachment;
            vkCmdBeginRendering(commands, &rendering);
            DrawTarget draw;
            draw.colors[0] = VK_FORMAT_R8G8B8A8_UNORM;
            draw.color_count = 1;
            draw.sharpness = sharpness;
            const VkViewport viewport{0, 0, static_cast<float>(kUsed.width), static_cast<float>(kUsed.height), 0, 1};
            ASSERT_TRUE((*sharpener)
                            ->Draw(commands, picture.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kUsed, draw,
                                   viewport, {{0, 0}, kUsed}));
            vkCmdEndRendering(commands);
            Layout(commands, target.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy copy{};
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageExtent = {kUsed.width, kUsed.height, 1};
            vkCmdCopyImageToBuffer(commands, target.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_, 1, &copy);
        });
        vmaInvalidateAllocation(device_->allocator(), readback_memory_, 0, VK_WHOLE_SIZE);
        std::vector<std::uint8_t> out(bytes, bytes + std::size_t{kUsed.width} * kUsed.height * 4);
        return out;
    };
    const auto at = [&](const std::vector<std::uint8_t>& image, std::uint32_t x, std::uint32_t y) {
        return &image[(std::size_t{y} * kUsed.width + x) * 4];
    };

    const std::vector<std::uint8_t> plain = draw_at(0.0F);
    EXPECT_NEAR(at(plain, 47, 24)[0], kDark, 1);
    EXPECT_NEAR(at(plain, 48, 24)[0], kLight, 1);
    EXPECT_NEAR(at(plain, 95, 47)[0], kLight, 1);
    EXPECT_NEAR(at(plain, 95, 47)[1], kLight, 1) << "nothing from outside the corner";

    const std::vector<std::uint8_t> sharp = draw_at(1.0F);
    EXPECT_NEAR(at(sharp, 10, 10)[0], kDark, 1) << "flat areas stay as they are";
    EXPECT_LT(at(sharp, 47, 24)[0], kDark - 3) << "the dark side of the edge darkens";
    EXPECT_GE(at(sharp, 47, 24)[0], kDark - 5) << "a halo beside the edge";
    EXPECT_LE(at(sharp, 48, 24)[0], kLight + 5) << "a halo beside the edge";
    EXPECT_GT(at(sharp, 48, 24)[0], kLight + 3) << "the light side brightens";
    for (const std::uint32_t y : {0U, 47U}) {
        const std::uint8_t* corner = at(sharp, 95, y);
        EXPECT_EQ(corner[0], corner[1]) << "no red from outside the corner at row " << y;
        EXPECT_EQ(corner[1], corner[2]);
    }
}

// An upscaler, or with `native` the same one anti-aliasing a scene drawn at
// the display's size.
struct Case {
    UpscalerKind kind;
    bool native = false;
};

// What every upscaler must do; the ramp tests below are SGSR 2's own.
class UpscalerTest : public Sgsr2Test, public ::testing::WithParamInterface<Case> {
protected:
    void SetUp() override {
        Sgsr2Test::SetUp();
        if (IsSkipped() || HasFatalFailure() || GetParam().kind != UpscalerKind::kFsr3) return;
        if (const char* const missing = Fsr3::Unsupported(*device_)) GTEST_SKIP() << missing;
    }
    static VkExtent2D Render() { return GetParam().native ? kDisplay : kRender; }
};

TEST_P(UpscalerTest, UpscalesAFlatSceneToItsColour) {
    constexpr VkImageUsageFlags kSampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const Image color = Make(Render(), VK_FORMAT_A2B10G10R10_UNORM_PACK32, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
    const Image depth =
        Make(Render(), VK_FORMAT_D32_SFLOAT, kSampled, VK_IMAGE_ASPECT_DEPTH_BIT, VK_SAMPLE_COUNT_4_BIT);
    // Black before the see-through draws: the whole scene is reactive.
    const Image opaque = Make(Render(), VK_FORMAT_A2B10G10R10_UNORM_PACK32, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
    const Image target =
        Make(kDisplay, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
             VK_IMAGE_ASPECT_COLOR_BIT);
    VkBufferCreateInfo buffer{};
    buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer.size = std::size_t{kDisplay.width} * kDisplay.height * 4;
    buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo host{};
    host.usage = VMA_MEMORY_USAGE_AUTO;
    host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo mapped{};
    ASSERT_EQ(vmaCreateBuffer(device_->allocator(), &buffer, &host, &readback_, &readback_memory_, &mapped),
              VK_SUCCESS);

    auto upscaler = Upscaler::Create(GetParam().kind, *device_, queue_lock_);
    ASSERT_TRUE(upscaler) << upscaler.error().message;
    const VkClearColorValue sky{{0.25F, 0.5F, 0.75F, 1.0F}};
    const VkClearDepthStencilValue middle{0.5F, 0};
    const VkImageSubresourceRange colour_range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    const VkImageSubresourceRange depth_range{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    Run([&](VkCommandBuffer commands) {
        Layout(commands, color.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        Layout(commands, depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdClearColorImage(commands, color.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &sky, 1, &colour_range);
        Layout(commands, opaque.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        const VkClearColorValue black{};
        vkCmdClearColorImage(commands, opaque.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &colour_range);
        Layout(commands, opaque.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        vkCmdClearDepthStencilImage(commands, depth.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &middle, 1,
                                    &depth_range);
        Layout(commands, color.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        Layout(commands, depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        Layout(commands, target.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    });

    CameraHistory history;
    Camera camera;
    camera.view_projection = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0.1F, 0, 0, -1, 0};
    for (int frame = 0; frame < 5; ++frame) {
        Run([&](VkCommandBuffer commands) {
            SceneInputs inputs;
            inputs.color = color.view;
            inputs.depth = depth.view;
            inputs.depth_samples = 4;
            inputs.render = Render();
            inputs.display = kDisplay;
            inputs.camera = history.Next(camera);
            if (frame >= 3) inputs.opaque = opaque.view;
            ASSERT_TRUE((*upscaler)->Record(commands, inputs));
            VkRenderingAttachmentInfo attachment{};
            attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            attachment.imageView = target.view;
            attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo rendering{};
            rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            rendering.renderArea.extent = kDisplay;
            rendering.layerCount = 1;
            rendering.colorAttachmentCount = 1;
            rendering.pColorAttachments = &attachment;
            vkCmdBeginRendering(commands, &rendering);
            DrawTarget draw;
            draw.colors[0] = VK_FORMAT_R8G8B8A8_UNORM;
            draw.color_count = 1;
            const VkViewport viewport{0, 0, static_cast<float>(kDisplay.width), static_cast<float>(kDisplay.height),
                                      0, 1};
            ASSERT_TRUE((*upscaler)->Draw(commands, draw, viewport, {{0, 0}, kDisplay}));
            vkCmdEndRendering(commands);
        });
    }
    Run([&](VkCommandBuffer commands) {
        Layout(commands, target.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {kDisplay.width, kDisplay.height, 1};
        vkCmdCopyImageToBuffer(commands, target.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_, 1, &copy);
    });
    vmaInvalidateAllocation(device_->allocator(), readback_memory_, 0, VK_WHOLE_SIZE);
    const auto* pixels = static_cast<const std::uint8_t*>(mapped.pMappedData);
    for (const std::array<std::uint32_t, 2> at : {std::array<std::uint32_t, 2>{0, 0}, {64, 32}, {127, 63}}) {
        const std::uint8_t* pixel = pixels + (std::size_t{at[1]} * kDisplay.width + at[0]) * 4;
        EXPECT_NEAR(pixel[0], 64, 3) << at[0] << "," << at[1];
        EXPECT_NEAR(pixel[1], 128, 3) << at[0] << "," << at[1];
        EXPECT_NEAR(pixel[2], 191, 3) << at[0] << "," << at[1];
        EXPECT_EQ(pixel[3], 255);
    }
    EXPECT_GT((*upscaler)->bytes(), 0U);
}

class Sgsr2RampTest : public Sgsr2Test {
protected:
    // The camera slides this far (clip units at the near depth) a frame to
    // move the picture 4 render pixels: 4 * 2 / 64 at w = 0.2.
    static constexpr float kStep = 0.025F;

    void SetUp() override {
        Sgsr2Test::SetUp();
        if (IsSkipped() || HasFatalFailure()) return;
        constexpr VkImageUsageFlags kSampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        for (const int offset : {1, 0, -4, -8, -12, -16, kDark, kStripe, kStripe + 1, kEdge, kEdge + 1}) {
            colors_[offset] = Make(kRender, VK_FORMAT_A2B10G10R10_UNORM_PACK32, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
        }
        for (Image& image : depths_) image = Make(kRender, VK_FORMAT_D32_SFLOAT, kSampled, VK_IMAGE_ASPECT_DEPTH_BIT);
        target_ =
            Make(kDisplay, VK_FORMAT_R8G8B8A8_UNORM,
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        VkBufferCreateInfo buffer{};
        buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer.size = std::size_t{kRender.width} * kRender.height * 4 * (colors_.size() + 1);
        buffer.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        VmaAllocationCreateInfo host{};
        host.usage = VMA_MEMORY_USAGE_AUTO;
        host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo mapped{};
        ASSERT_EQ(vmaCreateBuffer(device_->allocator(), &buffer, &host, &staging_, &staging_memory_, &mapped),
                  VK_SUCCESS);
        auto* texels = static_cast<std::uint32_t*>(mapped.pMappedData);
        std::size_t at = 0;
        for (const auto& [offset, image] : colors_) {
            for (std::uint32_t y = 0; y < kRender.height; ++y) {
                for (std::uint32_t x = 0; x < kRender.width; ++x) {
                    const int column = static_cast<int>(x);
                    texels[at++] = offset < kStripe ? Ramp(column + offset)
                                   : offset < kEdge ? Ramp(column == 30 + 3 * (offset - kStripe) ? 48 : 0)
                                                    : Ramp(column >= 32 - (offset - kEdge) ? 48 : 0);
                }
            }
        }
        auto* edge = reinterpret_cast<float*>(texels + at);
        for (std::uint32_t y = 0; y < kRender.height; ++y) {
            for (std::uint32_t x = 0; x < kRender.width; ++x) *edge++ = x < 32 ? kDepths[1] : kDepths[0];
        }
        vmaFlushAllocation(device_->allocator(), staging_memory_, 0, VK_WHOLE_SIZE);
        buffer.size = std::size_t{kDisplay.width} * kDisplay.height * 4;
        buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        ASSERT_EQ(vmaCreateBuffer(device_->allocator(), &buffer, &host, &readback_, &readback_memory_, &readback_info_),
                  VK_SUCCESS);
        Run([&](VkCommandBuffer commands) {
            VkDeviceSize from = 0;
            for (const auto& [offset, image] : colors_) {
                Layout(commands, image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
                VkBufferImageCopy copy{};
                copy.bufferOffset = from;
                copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                copy.imageExtent = {kRender.width, kRender.height, 1};
                vkCmdCopyBufferToImage(commands, staging_, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
                Layout(commands, image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                from += VkDeviceSize{kRender.width} * kRender.height * 4;
            }
            const VkImageSubresourceRange range{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
            for (std::size_t i = 0; i < depths_.size(); ++i) {
                Layout(commands, depths_[i].image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
                if (i < kDepths.size()) {
                    const VkClearDepthStencilValue value{kDepths[i], 0};
                    vkCmdClearDepthStencilImage(commands, depths_[i].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                                &value, 1, &range);
                } else {
                    VkBufferImageCopy copy{};
                    copy.bufferOffset = from;
                    copy.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
                    copy.imageExtent = {kRender.width, kRender.height, 1};
                    vkCmdCopyBufferToImage(commands, staging_, depths_[i].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                           1, &copy);
                }
                Layout(commands, depths_[i].image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
            Layout(commands, target_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        });
    }
    void TearDown() override {
        if (staging_ != VK_NULL_HANDLE) vmaDestroyBuffer(device_->allocator(), staging_, staging_memory_);
        Sgsr2Test::TearDown();
    }

    // Grey, 0 left of x = 16 and 1 right of x = 48.
    static std::uint32_t Ramp(int x) {
        const auto v = static_cast<std::uint32_t>(std::clamp((x - 16) / 32.0, 0.0, 1.0) * 1023.0 + 0.5);
        return v | v << 10 | v << 20 | 3U << 30;
    }

    // The ramp out of sight: dark all over.
    static constexpr int kDark = -64;
    // Pictures kStripe + k: dark, with one white column at x = 30 + 3k.
    static constexpr int kStripe = 200;
    // One edge, dark to white at x = 31.5, as a jitter of a quarter pixel
    // right (kEdge) and left (kEdge + 1) draws it: whole pixels, one apart.
    static constexpr int kEdge = 300;

    struct Frame {
        int offset = 0;
        std::size_t depth = 1;
        float camera_x = 0.0F;
        float jitter_x = 0.0F;
    };

    std::vector<int> Upscale(const std::vector<Frame>& frames) {
        std::vector<int> row;
        auto sgsr2 = Upscaler::Create(kind_, *device_, queue_lock_);
        EXPECT_TRUE(sgsr2) << sgsr2.error().message;
        if (!sgsr2) return row;
        const VkExtent2D display = kind_ == UpscalerKind::kTaa ? kRender : kDisplay;
        CameraHistory history;
        for (const Frame& frame : frames) {
            Camera camera;
            camera.view_projection = {1, 0, 0, frame.camera_x, 0, 1, 0, 0, 0, 0, 0, 0.1F, 0, 0, -1, 0};
            camera.jitter = {frame.jitter_x, 0.0F};
            Run([&](VkCommandBuffer commands) {
                SceneInputs inputs;
                inputs.color = colors_.at(frame.offset).view;
                inputs.depth = depths_[frame.depth].view;
                inputs.render = kRender;
                inputs.display = display;
                inputs.camera = history.Next(camera);
                ASSERT_TRUE((*sgsr2)->Record(commands, inputs));
                VkRenderingAttachmentInfo attachment{};
                attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                attachment.imageView = target_.view;
                attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                VkRenderingInfo rendering{};
                rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
                rendering.renderArea.extent = kDisplay;
                rendering.layerCount = 1;
                rendering.colorAttachmentCount = 1;
                rendering.pColorAttachments = &attachment;
                vkCmdBeginRendering(commands, &rendering);
                DrawTarget draw;
                draw.colors[0] = VK_FORMAT_R8G8B8A8_UNORM;
                draw.color_count = 1;
                const VkViewport viewport{0, 0, static_cast<float>(display.width), static_cast<float>(display.height),
                                          0, 1};
                ASSERT_TRUE((*sgsr2)->Draw(commands, draw, viewport, {{0, 0}, display}));
                vkCmdEndRendering(commands);
            });
        }
        Run([&](VkCommandBuffer commands) {
            Layout(commands, target_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy copy{};
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageExtent = {kDisplay.width, kDisplay.height, 1};
            vkCmdCopyImageToBuffer(commands, target_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_, 1, &copy);
            Layout(commands, target_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        });
        vmaInvalidateAllocation(device_->allocator(), readback_memory_, 0, VK_WHOLE_SIZE);
        const auto* pixels = static_cast<const std::uint8_t*>(readback_info_.pMappedData);
        for (std::uint32_t x = display.width * 5 / 16; x < display.width * 11 / 16; ++x) {
            row.push_back(pixels[(std::size_t{display.height / 2} * kDisplay.width + x) * 4]);
        }
        return row;
    }

    static double Difference(const std::vector<int>& a, const std::vector<int>& b) {
        double sum = 0.0;
        for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) sum += std::abs(a[i] - b[i]);
        return a.empty() ? 0.0 : sum / static_cast<double>(a.size());
    }

    // Reverse-Z: 0.5 is twice as near as 0.25.
    static constexpr std::array<float, 2> kDepths{0.25F, 0.5F};
    UpscalerKind kind_ = UpscalerKind::kSgsr2;
    std::map<int, Image> colors_;
    // kDepths, then the near one left of x = 32 and the far one right of it.
    std::array<Image, 3> depths_{};
    Image target_;
    VkBuffer staging_ = VK_NULL_HANDLE;
    VmaAllocation staging_memory_ = nullptr;
    VmaAllocationInfo readback_info_{};
};

// Last frame's picture is one render pixel to the left of this frame's, so
// it stays inside the colour box and only the depth can rule it out. Where
// the depth is unchanged SGSR 2 keeps it; where a nearer surface took the
// pixel's place it must show this frame alone, as a first frame does.
TEST_F(Sgsr2RampTest, DropsHistoryWhereLastFrameHeldAnotherSurface) {
    const std::vector<int> alone = Upscale({{1, 0}});
    const std::vector<int> kept = Upscale({{0, 0}, {0, 0}, {0, 0}, {0, 0}, {1, 0}});
    const std::vector<int> dropped = Upscale({{0, 0}, {0, 0}, {0, 0}, {0, 0}, {1, 1}});
    ASSERT_EQ(alone.size(), 48U);
    EXPECT_GT(Difference(kept, alone), 2.0) << "the test's history should have shown through";
    EXPECT_LT(Difference(dropped, alone), 0.5) << "history from another surface was kept";
}

// The camera stays still while the picture changes under it, as a character
// animates in place: what left the neighbourhood must not trail behind.
TEST_F(Sgsr2RampTest, DropsWhatAnimatedAwayUnderAStillCamera) {
    const std::vector<int> alone = Upscale({{0, 1}});
    const std::vector<int> animated = Upscale({{-16, 1}, {-16, 1}, {-16, 1}, {-16, 1}, {0, 1}});
    ASSERT_EQ(alone.size(), 48U);
    EXPECT_LT(Difference(animated, alone), 1.0) << "the old picture trailed";
}

TEST_F(Sgsr2RampTest, TaaDropsWhatAnimatedAwayUnderAStillCamera) {
    kind_ = UpscalerKind::kTaa;
    const std::vector<int> alone = Upscale({{0, 1}});
    const std::vector<int> animated = Upscale({{-16, 1}, {-16, 1}, {-16, 1}, {-16, 1}, {0, 1}});
    ASSERT_EQ(alone.size(), 24U);
    EXPECT_LT(Difference(animated, alone), 1.0) << "the old picture trailed";
}

// Column 31 is in an 8x8 group where nothing moved, but resolves a little of
// the white beside it. Once the white is gone that must not stay as an outline.
TEST_F(Sgsr2RampTest, TaaLeavesNoOutlineOfWhatMovedAway) {
    kind_ = UpscalerKind::kTaa;
    const Frame white{kEdge, 1, 0.0F, 0.1F};
    const Frame dark{kDark, 1, 0.0F, 0.1F};
    const std::vector<int> before = Upscale({white, white, white});
    const std::vector<int> after = Upscale({white, white, white, dark, dark});
    ASSERT_EQ(after.size(), 24U);
    EXPECT_GT(before[11], 5) << "the test's edge should have reached column 31";
    EXPECT_LE(after[11], 1) << "the edge left an outline";
}

// The jitter moves a hard edge by a whole pixel under a still camera. That is
// no change in the scene: history must steady the edge, not be dropped.
TEST_F(Sgsr2RampTest, SteadiesAHardEdgeUnderJitter) {
    std::vector<Frame> frames;
    for (int k = 0; k < 16; ++k) frames.push_back({kEdge + k % 2, 1, 0.0F, k % 2 == 0 ? 0.25F : -0.25F});
    std::vector<Frame> next = frames;
    next.push_back(frames.front());
    for (const UpscalerKind kind : {UpscalerKind::kSgsr2, UpscalerKind::kFsr3}) {
        if (kind == UpscalerKind::kFsr3 && Fsr3::Unsupported(*device_) != nullptr) continue;
        kind_ = kind;
        const double raw = Difference(Upscale({frames[0]}), Upscale({frames[1]}));
        const double jumped = Difference(Upscale(frames), Upscale(next));
        EXPECT_LT(jumped, 0.05 * raw) << (kind == UpscalerKind::kFsr3 ? "FSR 3.1" : "SGSR 2") << " showed the jitter";
    }
}

// A fast idle animation under a still camera: the picture flicks a texel
// back and forth each frame. History must steady it rather than show each
// frame's picture raw; without history the output jumps by `raw`. Dropping
// the clamped history's weight as well let 30% through, keeping it 25%.
TEST_F(Sgsr2RampTest, SteadiesAFastAnimationUnderAStillCamera) {
    std::vector<Frame> frames;
    for (int k = 0; k < 8; ++k) frames.push_back({kStripe + k % 2, 1, 0.0F});
    const std::vector<int> odd = Upscale(frames);
    frames.push_back({kStripe, 1, 0.0F});
    const std::vector<int> even = Upscale(frames);
    const double raw = Difference(Upscale({{kStripe, 1}}), Upscale({{kStripe + 1, 1}}));
    ASSERT_EQ(odd.size(), 48U);
    EXPECT_LT(Difference(odd, even), 0.27 * raw) << "the animation showed raw";
}

// A still camera over a depth edge keeps its history on both sides of it.
TEST_F(Sgsr2RampTest, KeepsHistoryBesideADepthEdge) {
    const std::vector<int> flat = Upscale(std::vector<Frame>(5, Frame{0, 1, 0.0F}));
    const std::vector<int> edged = Upscale(std::vector<Frame>(5, Frame{0, 2, 0.0F}));
    ASSERT_EQ(flat.size(), 48U);
    int worst = 0;
    for (std::size_t i = 0; i < flat.size(); ++i) worst = std::max(worst, std::abs(flat[i] - edged[i]));
    EXPECT_LE(worst, 1) << "history was dropped beside the edge";
}

// The camera slides 4 render pixels a frame. Over a picture that moves with
// it (the player's character) and one that stays in the world, the result
// must be near what a still camera gives; a still camera blends history
// differently, which leaves about 2 levels (camera motion alone gives 6.5).
TEST_F(Sgsr2RampTest, FollowsWhatMovesWithTheCameraAndWhatStaysInTheWorld) {
    std::vector<Frame> held;
    std::vector<Frame> world;
    for (int k = 0; k < 5; ++k) {
        held.push_back({0, 1, kStep * static_cast<float>(k)});
        world.push_back({-4 * k, 1, kStep * static_cast<float>(k)});
    }
    const std::vector<int> held_still = Upscale(std::vector<Frame>(5, Frame{0, 1, 0.0F}));
    const std::vector<int> world_still = Upscale(std::vector<Frame>(5, Frame{-16, 1, 0.0F}));
    ASSERT_EQ(held_still.size(), 48U);
    EXPECT_LT(Difference(Upscale(held), held_still), 2.5) << "what moves with the camera smeared";
    EXPECT_LT(Difference(Upscale(world), world_still), 1.0) << "the still world smeared";
}

// FSR 3.1 takes the same choice of motion (held_motion.glsl).
TEST_F(Sgsr2RampTest, Fsr3FollowsWhatMovesWithTheCameraAndWhatStaysInTheWorld) {
    if (const char* why = Fsr3::Unsupported(*device_)) GTEST_SKIP() << why;
    kind_ = UpscalerKind::kFsr3;
    std::vector<Frame> held;
    std::vector<Frame> world;
    for (int k = 0; k < 5; ++k) {
        held.push_back({0, 1, kStep * static_cast<float>(k)});
        world.push_back({-4 * k, 1, kStep * static_cast<float>(k)});
    }
    const std::vector<int> held_still = Upscale(std::vector<Frame>(5, Frame{0, 1, 0.0F}));
    const std::vector<int> world_still = Upscale(std::vector<Frame>(5, Frame{-16, 1, 0.0F}));
    ASSERT_EQ(held_still.size(), 48U);
    EXPECT_LT(Difference(Upscale(held), held_still), 2.5) << "what moves with the camera smeared";
    EXPECT_LT(Difference(Upscale(world), world_still), 1.0) << "the still world smeared";
}

// A buffer recorded before a resize is submitted after it: what it bound must
// still exist (the validation layer reports it otherwise).
TEST_P(UpscalerTest, ABufferRecordedBeforeAResizeStillRuns) {
    constexpr VkImageUsageFlags kSampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const Image color = Make(Render(), VK_FORMAT_A2B10G10R10_UNORM_PACK32, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
    const Image depth = Make(Render(), VK_FORMAT_D32_SFLOAT, kSampled, VK_IMAGE_ASPECT_DEPTH_BIT);
    const Image target =
        Make(kDisplay, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    auto upscaler = Upscaler::Create(GetParam().kind, *device_, queue_lock_);
    ASSERT_TRUE(upscaler) << upscaler.error().message;
    Run([&](VkCommandBuffer commands) {
        Layout(commands, color.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        Layout(commands, depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        Layout(commands, target.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    });

    CameraHistory history;
    Camera camera;
    camera.view_projection = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0.1F, 0, 0, -1, 0};
    const auto record = [&](VkCommandBuffer commands, VkExtent2D display) {
        SceneInputs inputs;
        inputs.color = color.view;
        inputs.depth = depth.view;
        inputs.render = GetParam().native ? display : kRender;
        inputs.display = display;
        inputs.camera = history.Next(camera);
        ASSERT_TRUE((*upscaler)->Record(commands, inputs));
        VkRenderingAttachmentInfo attachment{};
        attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        attachment.imageView = target.view;
        attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rendering{};
        rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        rendering.renderArea.extent = kDisplay;
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &attachment;
        vkCmdBeginRendering(commands, &rendering);
        DrawTarget draw;
        draw.colors[0] = VK_FORMAT_R8G8B8A8_UNORM;
        draw.color_count = 1;
        const VkViewport viewport{0, 0, static_cast<float>(kDisplay.width), static_cast<float>(kDisplay.height), 0, 1};
        ASSERT_TRUE((*upscaler)->Draw(commands, draw, viewport, {{0, 0}, kDisplay}));
        vkCmdEndRendering(commands);
    };

    VkCommandBufferAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate.commandPool = pool_;
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate.commandBufferCount = 2;
    std::array<VkCommandBuffer, 2> buffers{};
    ASSERT_EQ(vkAllocateCommandBuffers(device_->device(), &allocate, buffers.data()), VK_SUCCESS);
    const std::array<VkExtent2D, 2> displays{kDisplay, VkExtent2D{96, 48}};
    for (std::size_t i = 0; i < buffers.size(); ++i) {
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(buffers[i], &begin);
        record(buffers[i], displays[i]);
        vkEndCommandBuffer(buffers[i]);
    }
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 2;
    submit.pCommandBuffers = buffers.data();
    {
        const std::lock_guard guard(queue_lock_);
        ASSERT_EQ(vkQueueSubmit(device_->queue(), 1, &submit, VK_NULL_HANDLE), VK_SUCCESS);
        EXPECT_EQ(vkQueueWaitIdle(device_->queue()), VK_SUCCESS);
    }
    vkFreeCommandBuffers(device_->device(), pool_, 2, buffers.data());
}

INSTANTIATE_TEST_SUITE_P(Upscalers, UpscalerTest,
                         ::testing::Values(Case{UpscalerKind::kSgsr2}, Case{UpscalerKind::kFsr3},
                                           Case{UpscalerKind::kTaa, true}),
                         [](const ::testing::TestParamInfo<Case>& c) {
                             const char* const name = c.param.kind == UpscalerKind::kFsr3  ? "Fsr3"
                                                      : c.param.kind == UpscalerKind::kTaa ? "Taa"
                                                                                           : "Sgsr2";
                             return std::string(name) + (c.param.native ? "Native" : "");
                         });

}
}
