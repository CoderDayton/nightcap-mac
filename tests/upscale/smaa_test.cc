// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/smaa.h"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>
#include <vk_mem_alloc.h>

#include <cstdlib>
#include <cstring>
#include <functional>
#include <vector>

namespace nightcap::upscale {
namespace {

// Neither side a whole number of SMAA's 32x16 tiles.
constexpr VkExtent2D kSize{112, 56};
constexpr std::uint8_t kDark = 32, kLight = 224;

using Grey = std::vector<std::uint8_t>;

std::size_t At(std::uint32_t x, std::uint32_t y) { return std::size_t{y} * kSize.width + x; }

// Dark above, light below: the boundary is above row `row`, one row lower from
// column `step` on.
Grey Step(std::uint32_t row, std::uint32_t step) {
    Grey out(std::size_t{kSize.width} * kSize.height);
    for (std::uint32_t y = 0; y < kSize.height; ++y) {
        for (std::uint32_t x = 0; x < kSize.width; ++x) out[At(x, y)] = y < row + (x >= step ? 1 : 0) ? kDark : kLight;
    }
    return out;
}

// Needs the GPU, so it runs only with NIGHTCAP_SDL_TEST=1.
class SmaaTest : public ::testing::Test {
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
        pool.queueFamilyIndex = device_->queue_family();
        ASSERT_EQ(vkCreateCommandPool(device_->device(), &pool, nullptr, &pool_), VK_SUCCESS);

        Make(picture_, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        Make(target_, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        VkBufferCreateInfo buffer{};
        buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer.size = std::size_t{kSize.width} * kSize.height * 4;
        buffer.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo host{};
        host.usage = VMA_MEMORY_USAGE_AUTO;
        host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo mapped{};
        ASSERT_EQ(vmaCreateBuffer(device_->allocator(), &buffer, &host, &bytes_, &bytes_memory_, &mapped), VK_SUCCESS);
        mapped_ = static_cast<std::uint8_t*>(mapped.pMappedData);
        auto smaa = Smaa::Create(*device_);
        ASSERT_TRUE(smaa) << smaa.error().message;
        smaa_ = std::move(*smaa);
    }

    void TearDown() override {
        if (device_ != nullptr) {
            vkDeviceWaitIdle(device_->device());
            smaa_.reset();
            for (Image* image : {&picture_, &target_}) {
                vkDestroyImageView(device_->device(), image->view, nullptr);
                vmaDestroyImage(device_->allocator(), image->image, image->memory);
            }
            if (bytes_ != VK_NULL_HANDLE) vmaDestroyBuffer(device_->allocator(), bytes_, bytes_memory_);
            vkDestroyCommandPool(device_->device(), pool_, nullptr);
        }
        device_.reset();
        if (sdl_) SDL_Quit();
    }

    // `in` through SMAA, red channel back.
    Grey Smooth(const Grey& in) {
        for (std::size_t i = 0; i < in.size(); ++i) {
            std::memset(mapped_ + i * 4, in[i], 3);
            mapped_[i * 4 + 3] = 255;
        }
        vmaFlushAllocation(device_->allocator(), bytes_memory_, 0, VK_WHOLE_SIZE);
        Run([&](VkCommandBuffer commands) {
            VkBufferImageCopy copy{};
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageExtent = {kSize.width, kSize.height, 1};
            Layout(commands, picture_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            vkCmdCopyBufferToImage(commands, bytes_, picture_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
            Layout(commands, picture_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            ASSERT_TRUE(smaa_->Record(commands, picture_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kSize));

            Layout(commands, target_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            VkRenderingAttachmentInfo attachment{};
            attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            attachment.imageView = target_.view;
            attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo rendering{};
            rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            rendering.renderArea.extent = kSize;
            rendering.layerCount = 1;
            rendering.colorAttachmentCount = 1;
            rendering.pColorAttachments = &attachment;
            vkCmdBeginRendering(commands, &rendering);
            DrawTarget draw;
            draw.colors[0] = VK_FORMAT_R8G8B8A8_UNORM;
            draw.color_count = 1;
            ASSERT_TRUE(smaa_->Draw(commands, draw));
            vkCmdEndRendering(commands);
            Layout(commands, target_.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            vkCmdCopyImageToBuffer(commands, target_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, bytes_, 1, &copy);
        });
        vmaInvalidateAllocation(device_->allocator(), bytes_memory_, 0, VK_WHOLE_SIZE);
        Grey out(in.size());
        for (std::size_t i = 0; i < out.size(); ++i) out[i] = mapped_[i * 4];
        return out;
    }

private:
    struct Image {
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VmaAllocation memory = nullptr;
    };

    void Make(Image& out, VkImageUsageFlags usage) {
        VkImageCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = VK_FORMAT_R8G8B8A8_UNORM;
        info.extent = {kSize.width, kSize.height, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = usage;
        VmaAllocationCreateInfo allocation{};
        allocation.usage = VMA_MEMORY_USAGE_AUTO;
        ASSERT_EQ(vmaCreateImage(device_->allocator(), &info, &allocation, &out.image, &out.memory, nullptr),
                  VK_SUCCESS);
        VkImageViewCreateInfo view{};
        view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view.image = out.image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = info.format;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        ASSERT_EQ(vkCreateImageView(device_->device(), &view, nullptr, &out.view), VK_SUCCESS);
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
        ASSERT_EQ(vkQueueSubmit(device_->queue(), 1, &submit, VK_NULL_HANDLE), VK_SUCCESS);
        vkQueueWaitIdle(device_->queue());
        vkFreeCommandBuffers(device_->device(), pool_, 1, &commands);
    }

    static void Layout(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to) {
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
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo dependency{};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(commands, &dependency);
    }

    std::unique_ptr<graphics::VulkanDevice> device_;
    std::unique_ptr<Smaa> smaa_;
    VkCommandPool pool_ = VK_NULL_HANDLE;
    Image picture_;
    Image target_;
    VkBuffer bytes_ = VK_NULL_HANDLE;
    VmaAllocation bytes_memory_ = nullptr;
    std::uint8_t* mapped_ = nullptr;
    bool sdl_ = false;
};

TEST_F(SmaaTest, LeavesFlatAndStraightEdgesAlone) {
    const Grey flat(std::size_t{kSize.width} * kSize.height, kLight);
    EXPECT_EQ(Smooth(flat), flat);
    const Grey straight = Step(24, kSize.width);
    EXPECT_EQ(Smooth(straight), straight);
}

TEST_F(SmaaTest, BlendsAStepAndNothingElse) {
    const Grey in = Step(24, 56);
    const Grey out = Smooth(in);
    // Either side of the step the stair becomes a ramp.
    EXPECT_GT(out[At(55, 24)], kDark + 20) << "the light side's end";
    EXPECT_LT(out[At(55, 24)], kLight - 20);
    EXPECT_GT(out[At(56, 24)], kDark + 20) << "the dark side's end";
    EXPECT_LT(out[At(56, 24)], kLight - 20);
    for (std::uint32_t y = 0; y < kSize.height; ++y) {
        for (std::uint32_t x = 0; x < kSize.width; ++x) {
            if (y >= 23 && y <= 25) continue;
            ASSERT_EQ(out[At(x, y)], in[At(x, y)]) << "away from the edge at " << x << "," << y;
        }
    }
}

// Slanted edges, as a model's outline draws them: stairs of every row.
TEST_F(SmaaTest, SoftensSlantedEdges) {
    for (const int run : {1, 2, 4, -2}) {  // columns per row; negative: rows per column
        Grey in(std::size_t{kSize.width} * kSize.height);
        for (std::uint32_t y = 0; y < kSize.height; ++y) {
            for (std::uint32_t x = 0; x < kSize.width; ++x) {
                const int at = static_cast<int>(x);
                const int edge = run > 0 ? 20 + static_cast<int>(y) * run / 2 : 20 + static_cast<int>(y) / -run;
                in[At(x, y)] = at < edge ? kDark : kLight;
            }
        }
        const Grey out = Smooth(in);
        int between = 0;
        for (const std::uint8_t value : out) between += value > kDark + 12 && value < kLight - 12;
        std::printf("run %d: %d in-between pixels\n", run, between);
        EXPECT_GT(between, 8) << "run " << run;
    }
}

// A step on a tile corner must come out as one inside a tile does.
TEST_F(SmaaTest, TreatsATileBoundaryLikeAnyOtherPixel) {
    const Grey inside = Smooth(Step(24, 49));
    const Grey boundary = Smooth(Step(32, 64));
    for (std::uint32_t y = 0; y < 9; ++y) {
        for (std::uint32_t x = 0; x < 24; ++x) {
            EXPECT_NEAR(boundary[At(52 + x, 28 + y)], inside[At(37 + x, 20 + y)], 1) << x << "," << y;
        }
    }
}

}  // namespace
}  // namespace nightcap::upscale
