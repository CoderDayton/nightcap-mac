// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <vulkan/vulkan.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <span>

#include "nightcap/graphics/present_mode_policy.h"

namespace nightcap::graphics {

inline constexpr std::uint32_t kPreferredSwapchainImages = 3;
// A generated frame takes an image of its own beside each real one, and both wait to be shown.
inline constexpr std::uint32_t kGeneratedFrameImages = 2;

// NIGHTCAP_FRAMEGEN=1, read once.
bool FrameGenerationOn();

struct PresentModeChoice {
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    VkPresentModeKHR preferred = VK_PRESENT_MODE_FIFO_KHR;
    bool fell_back = false;
};

PresentModeChoice ChoosePresentMode(PresentModePolicy policy, std::span<const VkPresentModeKHR> available);
PresentModeChoice ChoosePresentMode(PresentModePolicy policy, std::span<const VkPresentModeKHR> available,
                                    std::atomic<bool>& fallback_logged);

std::uint32_t SwapchainImageCount(std::uint32_t surface_min, std::uint32_t surface_max, std::uint32_t extra = 0);

using SwapchainCreate = std::function<VkResult(const VkSwapchainCreateInfoKHR&)>;
VkResult CreateSwapchainWithFallback(VkSwapchainCreateInfoKHR& info, VkPresentModeKHR fallback,
                                     const SwapchainCreate& create);

const char* PresentModeKhrName(VkPresentModeKHR mode);

}
