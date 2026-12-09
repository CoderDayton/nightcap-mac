// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/vulkan_present_mode.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace nightcap::graphics {
namespace {

constexpr VkPresentModeKHR kImmediate = VK_PRESENT_MODE_IMMEDIATE_KHR;
constexpr VkPresentModeKHR kMailbox = VK_PRESENT_MODE_MAILBOX_KHR;
constexpr VkPresentModeKHR kFifo = VK_PRESENT_MODE_FIFO_KHR;
constexpr VkPresentModeKHR kRelaxed = VK_PRESENT_MODE_FIFO_RELAXED_KHR;
constexpr VkPresentModeKHR kLatest = VK_PRESENT_MODE_FIFO_LATEST_READY_KHR;

VkPresentModeKHR Chosen(PresentModePolicy policy, std::vector<VkPresentModeKHR> modes) {
    return ChoosePresentMode(policy, modes).mode;
}

TEST(VulkanPresentModeTest, VsyncPrefersLatestReadyThenMailbox) {
    EXPECT_EQ(Chosen(PresentModePolicy::kVsync, {kFifo, kMailbox, kLatest, kImmediate}), kLatest);
    EXPECT_EQ(Chosen(PresentModePolicy::kVsync, {kFifo, kMailbox, kImmediate}), kMailbox);
    EXPECT_EQ(Chosen(PresentModePolicy::kVsync, {kFifo, kRelaxed, kImmediate}), kRelaxed);
    EXPECT_EQ(Chosen(PresentModePolicy::kVsync, {kFifo, kImmediate}), kFifo);
}

TEST(VulkanPresentModeTest, UnthrottledPrefersImmediateThenMailbox) {
    EXPECT_EQ(Chosen(PresentModePolicy::kUnthrottled, {kFifo, kMailbox, kImmediate}), kImmediate);
    EXPECT_EQ(Chosen(PresentModePolicy::kUnthrottled, {kFifo, kMailbox}), kMailbox);
    EXPECT_EQ(Chosen(PresentModePolicy::kUnthrottled, {kFifo, kRelaxed}), kRelaxed);
    EXPECT_EQ(Chosen(PresentModePolicy::kUnthrottled, {kFifo}), kFifo);
}

TEST(VulkanPresentModeTest, ExplicitModesTakeThemselvesWhenOffered) {
    const std::vector<VkPresentModeKHR> all{kFifo, kMailbox, kImmediate, kRelaxed, kLatest};
    EXPECT_EQ(Chosen(PresentModePolicy::kFifo, all), kFifo);
    EXPECT_EQ(Chosen(PresentModePolicy::kMailbox, all), kMailbox);
    EXPECT_EQ(Chosen(PresentModePolicy::kImmediate, all), kImmediate);
    EXPECT_FALSE(ChoosePresentMode(PresentModePolicy::kImmediate, all).fell_back);
}

TEST(VulkanPresentModeTest, MissingExplicitModeStaysInItsLatencyClassAndLogsOnce) {
    std::atomic<bool> logged{false};
    ::testing::internal::CaptureStderr();
    const PresentModeChoice immediate =
        ChoosePresentMode(PresentModePolicy::kImmediate, std::vector{kFifo, kMailbox}, logged);
    const PresentModeChoice again =
        ChoosePresentMode(PresentModePolicy::kMailbox, std::vector{kFifo, kRelaxed}, logged);
    const std::string log = ::testing::internal::GetCapturedStderr();
    EXPECT_EQ(immediate.mode, kMailbox);
    EXPECT_EQ(immediate.preferred, kImmediate);
    EXPECT_TRUE(immediate.fell_back);
    EXPECT_EQ(again.mode, kRelaxed);
    EXPECT_EQ(log, "  [vulkan] present_mode=immediate unsupported; using mailbox\n");
}

TEST(VulkanPresentModeTest, NothingKnownOfferedFallsBackToFifo) {
    EXPECT_EQ(Chosen(PresentModePolicy::kUnthrottled, {}), kFifo);
    EXPECT_EQ(Chosen(PresentModePolicy::kVsync, {VK_PRESENT_MODE_SHARED_DEMAND_REFRESH_KHR}), kFifo);
}

TEST(VulkanPresentModeTest, ImageCountIsThreeClampedToTheSurface) {
    EXPECT_EQ(SwapchainImageCount(2, 8), 3U);
    EXPECT_EQ(SwapchainImageCount(1, 0), 3U);
    EXPECT_EQ(SwapchainImageCount(4, 8), 4U);
    EXPECT_EQ(SwapchainImageCount(2, 2), 2U);
    EXPECT_EQ(SwapchainImageCount(0, 0), 3U);
}

TEST(VulkanPresentModeTest, GeneratedFramesAddImagesWithinTheSurface) {
    EXPECT_EQ(SwapchainImageCount(2, 8, 2), 5U);
    EXPECT_EQ(SwapchainImageCount(2, 4, 2), 4U);
    EXPECT_EQ(SwapchainImageCount(2, 0, 2), 5U);
}

TEST(VulkanPresentModeTest, CreateRetriesOnceWithTheFallbackMode) {
    VkSwapchainCreateInfoKHR info{};
    info.presentMode = kImmediate;
    std::vector<VkPresentModeKHR> tried;
    ::testing::internal::CaptureStderr();
    const VkResult result = CreateSwapchainWithFallback(info, kFifo, [&](const VkSwapchainCreateInfoKHR& i) {
        tried.push_back(i.presentMode);
        return i.presentMode == kFifo ? VK_SUCCESS : VK_ERROR_INITIALIZATION_FAILED;
    });
    const std::string log = ::testing::internal::GetCapturedStderr();
    EXPECT_EQ(result, VK_SUCCESS);
    EXPECT_EQ(tried, (std::vector{kImmediate, kFifo}));
    EXPECT_EQ(info.presentMode, kFifo);
    EXPECT_EQ(log, "  [vulkan] swapchain presentMode immediate failed (-3); retrying with fifo\n");
}

TEST(VulkanPresentModeTest, CreateDoesNotRetrySuccessFallbackOrFatalErrors) {
    for (const VkResult fatal :
         {VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_DEVICE_LOST, VK_ERROR_SURFACE_LOST_KHR,
          VK_ERROR_NATIVE_WINDOW_IN_USE_KHR}) {
        VkSwapchainCreateInfoKHR info{};
        info.presentMode = kMailbox;
        int calls = 0;
        EXPECT_EQ(CreateSwapchainWithFallback(info, kFifo,
                                              [&](const VkSwapchainCreateInfoKHR&) {
                                                  ++calls;
                                                  return fatal;
                                              }),
                  fatal);
        EXPECT_EQ(calls, 1);
    }
    VkSwapchainCreateInfoKHR info{};
    info.presentMode = kFifo;
    int calls = 0;
    EXPECT_EQ(CreateSwapchainWithFallback(info, kFifo,
                                          [&](const VkSwapchainCreateInfoKHR&) {
                                              ++calls;
                                              return VK_ERROR_INITIALIZATION_FAILED;
                                          }),
              VK_ERROR_INITIALIZATION_FAILED);
    EXPECT_EQ(calls, 1);
}

TEST(VulkanPresentModeTest, ModeNames) {
    EXPECT_STREQ(PresentModeKhrName(kImmediate), "immediate");
    EXPECT_STREQ(PresentModeKhrName(kMailbox), "mailbox");
    EXPECT_STREQ(PresentModeKhrName(kFifo), "fifo");
    EXPECT_STREQ(PresentModeKhrName(kRelaxed), "fifo-relaxed");
    EXPECT_STREQ(PresentModeKhrName(kLatest), "fifo-latest-ready");
    EXPECT_STREQ(PresentModeKhrName(VK_PRESENT_MODE_SHARED_DEMAND_REFRESH_KHR), "other");
}

}
}
