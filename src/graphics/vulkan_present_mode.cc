// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/vulkan_present_mode.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string_view>

namespace nightcap::graphics {
namespace {

std::span<const VkPresentModeKHR> Preferences(PresentModePolicy policy) {
    static constexpr VkPresentModeKHR kVsync[] = {
        VK_PRESENT_MODE_FIFO_LATEST_READY_KHR, VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_FIFO_RELAXED_KHR,
        VK_PRESENT_MODE_FIFO_KHR};
    static constexpr VkPresentModeKHR kLowLatency[] = {
        VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_FIFO_RELAXED_KHR,
        VK_PRESENT_MODE_FIFO_KHR};
    static constexpr VkPresentModeKHR kMailbox[] = {
        VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_FIFO_LATEST_READY_KHR, VK_PRESENT_MODE_FIFO_RELAXED_KHR,
        VK_PRESENT_MODE_FIFO_KHR};
    static constexpr VkPresentModeKHR kFifo[] = {VK_PRESENT_MODE_FIFO_KHR};
    const auto list = [](const auto& modes) { return std::span<const VkPresentModeKHR>(modes); };
    switch (policy) {
    case PresentModePolicy::kVsync: return list(kVsync);
    case PresentModePolicy::kUnthrottled:
    case PresentModePolicy::kImmediate: return list(kLowLatency);
    case PresentModePolicy::kMailbox: return list(kMailbox);
    case PresentModePolicy::kFifo: break;
    }
    return list(kFifo);
}

bool IsExplicit(PresentModePolicy policy) {
    return policy == PresentModePolicy::kFifo || policy == PresentModePolicy::kMailbox ||
           policy == PresentModePolicy::kImmediate;
}

bool IsFatal(VkResult result) {
    return result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY ||
           result == VK_ERROR_DEVICE_LOST || result == VK_ERROR_SURFACE_LOST_KHR ||
           result == VK_ERROR_NATIVE_WINDOW_IN_USE_KHR;
}

std::atomic<bool> g_fallback_logged{false};

}

PresentModeChoice ChoosePresentMode(PresentModePolicy policy, std::span<const VkPresentModeKHR> available) {
    return ChoosePresentMode(policy, available, g_fallback_logged);
}

PresentModeChoice ChoosePresentMode(PresentModePolicy policy, std::span<const VkPresentModeKHR> available,
                                    std::atomic<bool>& fallback_logged) {
    const std::span<const VkPresentModeKHR> preferences = Preferences(policy);
    PresentModeChoice choice;
    choice.preferred = preferences.front();
    const auto offered = [&](VkPresentModeKHR mode) {
        return std::find(available.begin(), available.end(), mode) != available.end();
    };
    const auto found = std::find_if(preferences.begin(), preferences.end(), offered);
    choice.mode = found != preferences.end() ? *found : VK_PRESENT_MODE_FIFO_KHR;
    choice.fell_back = choice.mode != choice.preferred;
    if (choice.fell_back && IsExplicit(policy) && !fallback_logged.exchange(true)) {
        std::fprintf(stderr, "  [vulkan] present_mode=%s unsupported; using %s\n", PresentModeKhrName(choice.preferred),
                     PresentModeKhrName(choice.mode));
    }
    return choice;
}

std::uint32_t SwapchainImageCount(std::uint32_t surface_min, std::uint32_t surface_max, std::uint32_t extra) {
    const std::uint32_t most = surface_max == 0 ? std::numeric_limits<std::uint32_t>::max() : surface_max;
    return std::clamp(kPreferredSwapchainImages + extra, std::min(surface_min, most), most);
}

bool FrameGenerationOn() {
    static const bool on = [] {
        const char* value = std::getenv("NIGHTCAP_FRAMEGEN");
        return value != nullptr && std::string_view(value) == "1";
    }();
    return on;
}

VkResult CreateSwapchainWithFallback(VkSwapchainCreateInfoKHR& info, VkPresentModeKHR fallback,
                                     const SwapchainCreate& create) {
    const VkResult first = create(info);
    if (first == VK_SUCCESS || info.presentMode == fallback || IsFatal(first)) return first;
    std::fprintf(stderr, "  [vulkan] swapchain presentMode %s failed (%d); retrying with %s\n",
                 PresentModeKhrName(info.presentMode), static_cast<int>(first), PresentModeKhrName(fallback));
    info.presentMode = fallback;
    return create(info);
}

const char* PresentModeKhrName(VkPresentModeKHR mode) {
    switch (mode) {
    case VK_PRESENT_MODE_IMMEDIATE_KHR: return "immediate";
    case VK_PRESENT_MODE_MAILBOX_KHR: return "mailbox";
    case VK_PRESENT_MODE_FIFO_KHR: return "fifo";
    case VK_PRESENT_MODE_FIFO_RELAXED_KHR: return "fifo-relaxed";
    case VK_PRESENT_MODE_FIFO_LATEST_READY_KHR: return "fifo-latest-ready";
    default: return "other";
    }
}

}
