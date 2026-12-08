// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstdio>
#include <optional>
#include <utility>

#include "headset_impl.h"

namespace nightcap::vr {
namespace {

struct FormatPair {
    VkFormat unorm, srgb;
};
constexpr FormatPair kRgba{VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB};
constexpr FormatPair kBgra{VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB};

std::optional<std::pair<FormatPair, bool>> Family(VkFormat format) {
    for (const FormatPair& pair : {kRgba, kBgra}) {
        if (format == pair.unorm) return std::pair{pair, false};
        if (format == pair.srgb) return std::pair{pair, true};
    }
    return std::nullopt;
}

struct Pick {
    VkFormat format;
    bool copy;
};

// A copy keeps the eye's bytes; it only needs the same channel order. A blit
// across orders must keep the encoding, or it would convert the colours.
std::vector<Pick> Candidates(VkFormat eye, bool srgb) {
    const auto family = Family(eye);
    if (!family) return {{eye, true}};
    const auto [same, eye_srgb] = *family;
    const FormatPair other = same.unorm == kRgba.unorm ? kBgra : kRgba;
    return {
        {srgb ? same.srgb : same.unorm, true},
        {srgb ? same.unorm : same.srgb, true},
        {eye_srgb ? other.srgb : other.unorm, false}};
}

void Barrier(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to) {
    auto barrier = Vk<VkImageMemoryBarrier2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.srcAccessMask = from == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_2_MEMORY_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    auto dependency = Vk<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
}

}

void Headset::Impl::DestroySwapchains() {
    for (Swapchain& swapchain : swapchains) {
        if (swapchain.handle != XR_NULL_HANDLE) api.xrDestroySwapchain(swapchain.handle);
        swapchain = {};
    }
}

bool Headset::Impl::EnsureSwapchains(const EyeImage (&eyes)[2]) {
    const auto matches = [&](std::size_t eye) {
        const Swapchain& s = swapchains[eye];
        return s.handle != XR_NULL_HANDLE && s.extent.width == eyes[eye].extent.width &&
               s.extent.height == eyes[eye].extent.height;
    };
    if (matches(0) && matches(1)) return true;
    if (swapchains_failed) return false;
    DestroySwapchains();

    std::uint32_t count = 0;
    api.xrEnumerateSwapchainFormats(session, 0, &count, nullptr);
    std::vector<std::int64_t> offered(count);
    api.xrEnumerateSwapchainFormats(session, count, &count, offered.data());
    const bool srgb = options.srgb.value_or(!steamvr);
    std::optional<Pick> pick;
    for (const Pick& candidate : Candidates(eyes[0].format, srgb)) {
        if (std::ranges::find(offered, static_cast<std::int64_t>(candidate.format)) != offered.end()) {
            pick = candidate;
            break;
        }
    }
    if (!pick) {
        std::fprintf(stderr, "[vr] the runtime takes no image format the eyes can be copied into (eye format %d)\n",
                     static_cast<int>(eyes[0].format));
        swapchains_failed = true;
        return false;
    }
    for (std::size_t eye = 0; eye < 2; ++eye) {
        Swapchain& swapchain = swapchains[eye];
        auto create = Xr<XrSwapchainCreateInfo>(XR_TYPE_SWAPCHAIN_CREATE_INFO);
        create.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
        create.format = pick->format;
        create.sampleCount = 1;
        create.width = eyes[eye].extent.width;
        create.height = eyes[eye].extent.height;
        create.faceCount = 1;
        create.arraySize = 1;
        create.mipCount = 1;
        if (!Check(api.xrCreateSwapchain(session, &create, &swapchain.handle), "xrCreateSwapchain")) {
            swapchains_failed = true;
            DestroySwapchains();
            return false;
        }
        api.xrEnumerateSwapchainImages(swapchain.handle, 0, &count, nullptr);
        std::vector<XrSwapchainImageVulkan2KHR> images(
            count, Xr<XrSwapchainImageVulkan2KHR>(XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR));
        api.xrEnumerateSwapchainImages(swapchain.handle, count, &count,
                                       reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data()));
        for (const XrSwapchainImageVulkan2KHR& image : images) swapchain.images.push_back(image.image);
        swapchain.format = pick->format;
        swapchain.extent = eyes[eye].extent;
        swapchain.copy = pick->copy;
    }
    std::fprintf(stderr, "[vr] eye images %ux%u, format %d, %s\n", eyes[0].extent.width, eyes[0].extent.height,
                 static_cast<int>(pick->format), pick->copy ? "copied" : "blitted");
    return true;
}

bool Headset::Record(VkCommandBuffer commands, const EyeImage (&eyes)[2]) {
    Impl& impl = *impl_;
    const std::lock_guard guard(impl.lock);
    if (!impl.running || !impl.waited || impl.began) return false;
    const Api& api = impl.api;
    {
        const std::lock_guard queue(*impl.queue_lock);
        const auto begin = Xr<XrFrameBeginInfo>(XR_TYPE_FRAME_BEGIN_INFO);
        if (!impl.Check(api.xrBeginFrame(impl.session, &begin), "xrBeginFrame")) {
            impl.waited = false;
            return false;
        }
    }
    impl.began = true;
    impl.began_by = std::this_thread::get_id();
    if (!impl.frame.shouldRender || !impl.EnsureSwapchains(eyes)) return false;

    for (std::size_t eye = 0; eye < 2; ++eye) {
        Swapchain& swapchain = impl.swapchains[eye];
        {
            const std::lock_guard queue(*impl.queue_lock);
            const auto acquire = Xr<XrSwapchainImageAcquireInfo>(XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO);
            if (!impl.Check(api.xrAcquireSwapchainImage(swapchain.handle, &acquire, &swapchain.acquired),
                            "xrAcquireSwapchainImage")) {
                swapchain.acquired = UINT32_MAX;
                return false;
            }
            auto wait = Xr<XrSwapchainImageWaitInfo>(XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO);
            wait.timeout = XR_INFINITE_DURATION;
            if (!impl.Check(api.xrWaitSwapchainImage(swapchain.handle, &wait), "xrWaitSwapchainImage")) return false;
        }
        const VkImage target = swapchain.images[swapchain.acquired];
        Barrier(commands, target, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        const VkExtent2D size = swapchain.extent;
        if (swapchain.copy) {
            VkImageCopy copy{};
            copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.dstSubresource = copy.srcSubresource;
            copy.extent = {size.width, size.height, 1};
            vkCmdCopyImage(commands, eyes[eye].image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        } else {
            VkImageBlit blit{};
            blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            blit.dstSubresource = blit.srcSubresource;
            blit.srcOffsets[1] = {static_cast<std::int32_t>(size.width), static_cast<std::int32_t>(size.height), 1};
            blit.dstOffsets[1] = blit.srcOffsets[1];
            vkCmdBlitImage(commands, eyes[eye].image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
        }
        Barrier(commands, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }
    impl.recorded = true;
    return true;
}

void Headset::Impl::EndFrame(bool show) {
    const std::lock_guard queue(*queue_lock);
    for (Swapchain& swapchain : swapchains) {
        if (swapchain.acquired == UINT32_MAX) continue;
        const auto release = Xr<XrSwapchainImageReleaseInfo>(XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO);
        Check(api.xrReleaseSwapchainImage(swapchain.handle, &release), "xrReleaseSwapchainImage");
        swapchain.acquired = UINT32_MAX;
    }
    std::array<XrCompositionLayerProjectionView, 2> layer_views{};
    auto layer = Xr<XrCompositionLayerProjection>(XR_TYPE_COMPOSITION_LAYER_PROJECTION);
    const XrCompositionLayerBaseHeader* layers[] = {reinterpret_cast<const XrCompositionLayerBaseHeader*>(&layer)};
    if (show) {
        for (std::size_t eye = 0; eye < 2; ++eye) {
            const Transform pose = Compose(head, {{}, {eye == 0 ? -half_ipd : half_ipd, 0, 0}});
            XrCompositionLayerProjectionView& out = layer_views[eye];
            out = Xr<XrCompositionLayerProjectionView>(XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW);
            out.pose.orientation = {pose.rotation.x, pose.rotation.y, pose.rotation.z, pose.rotation.w};
            out.pose.position = {pose.position.x, pose.position.y, pose.position.z};
            const Fov& drawn = fov.rendered[eye];
            out.fov = {drawn.left, drawn.right, drawn.up, drawn.down};
            out.subImage.swapchain = swapchains[eye].handle;
            out.subImage.imageRect.extent = {
                static_cast<std::int32_t>(swapchains[eye].extent.width),
                static_cast<std::int32_t>(swapchains[eye].extent.height)};
        }
        layer.space = base;
        layer.viewCount = 2;
        layer.views = layer_views.data();
    }
    auto end = Xr<XrFrameEndInfo>(XR_TYPE_FRAME_END_INFO);
    end.displayTime = frame.predictedDisplayTime;
    end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    end.layerCount = show ? 1 : 0;
    end.layers = show ? layers : nullptr;
    Check(api.xrEndFrame(session, &end), "xrEndFrame");
}

void Headset::Submitted(bool ok) {
    Impl& impl = *impl_;
    const std::lock_guard guard(impl.lock);
    if (!impl.began || impl.began_by != std::this_thread::get_id()) return;
    impl.EndFrame(ok && impl.recorded);
    impl.waited = impl.began = impl.recorded = false;
}

}
