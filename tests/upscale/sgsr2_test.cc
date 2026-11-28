// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/sgsr2.h"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>
#include <vk_mem_alloc.h>

#include <array>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>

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
    EXPECT_EQ(vmaCreateImage(device_->allocator(), &info, &allocation, &out.image, &out.memory, nullptr), VK_SUCCESS);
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

TEST_F(Sgsr2Test, UpscalesAFlatSceneToItsColour) {
  constexpr VkImageUsageFlags kSampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  const Image color = Make(kRender, VK_FORMAT_A2B10G10R10_UNORM_PACK32, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
  const Image depth = Make(kRender, VK_FORMAT_D32_SFLOAT, kSampled, VK_IMAGE_ASPECT_DEPTH_BIT, VK_SAMPLE_COUNT_4_BIT);
  // Black before the see-through draws: the whole scene is reactive.
  const Image opaque = Make(kRender, VK_FORMAT_A2B10G10R10_UNORM_PACK32, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
  const Image target = Make(kDisplay, VK_FORMAT_R8G8B8A8_UNORM,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                            VK_IMAGE_ASPECT_COLOR_BIT);
  VkBufferCreateInfo buffer{};
  buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  buffer.size = std::size_t{kDisplay.width} * kDisplay.height * 4;
  buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  VmaAllocationCreateInfo host{};
  host.usage = VMA_MEMORY_USAGE_AUTO;
  host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  VmaAllocationInfo mapped{};
  ASSERT_EQ(vmaCreateBuffer(device_->allocator(), &buffer, &host, &readback_, &readback_memory_, &mapped), VK_SUCCESS);

  auto sgsr2 = Sgsr2::Create(*device_, queue_lock_);
  ASSERT_TRUE(sgsr2) << sgsr2.error().message;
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
      inputs.render = kRender;
      inputs.display = kDisplay;
      inputs.camera = history.Next(camera);
      if (frame >= 3) inputs.opaque = opaque.view;
      ASSERT_TRUE((*sgsr2)->Record(commands, inputs));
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
      const VkViewport viewport{0, 0, static_cast<float>(kDisplay.width), static_cast<float>(kDisplay.height), 0, 1};
      ASSERT_TRUE((*sgsr2)->Draw(commands, draw, viewport, {{0, 0}, kDisplay}));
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
  EXPECT_GT((*sgsr2)->bytes(), 0U);
}

// A buffer recorded before a resize is submitted after it: what it bound must
// still exist (the validation layer reports it otherwise).
TEST_F(Sgsr2Test, ABufferRecordedBeforeAResizeStillRuns) {
  constexpr VkImageUsageFlags kSampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  const Image color = Make(kRender, VK_FORMAT_A2B10G10R10_UNORM_PACK32, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
  const Image depth = Make(kRender, VK_FORMAT_D32_SFLOAT, kSampled, VK_IMAGE_ASPECT_DEPTH_BIT);
  const Image target = Make(kDisplay, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                            VK_IMAGE_ASPECT_COLOR_BIT);
  auto sgsr2 = Sgsr2::Create(*device_, queue_lock_);
  ASSERT_TRUE(sgsr2) << sgsr2.error().message;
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
    inputs.render = kRender;
    inputs.display = display;
    inputs.camera = history.Next(camera);
    ASSERT_TRUE((*sgsr2)->Record(commands, inputs));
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
    ASSERT_TRUE((*sgsr2)->Draw(commands, draw, viewport, {{0, 0}, kDisplay}));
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

}
}
