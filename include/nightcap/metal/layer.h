// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_METAL_LAYER_H_
#define NIGHTCAP_METAL_LAYER_H_

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/graphics/overlay_compositor.h"
#include "nightcap/graphics/present_scaler.h"
#include "nightcap/graphics/vulkan_swapchain.h"
#include "nightcap/metal/device.h"
#include "nightcap/metal/resources.h"

struct SDL_Window;

namespace nightcap::metal {

// CAMetalLayer's drawables: a window's swapchain images as textures.
class Layer final : public ImageOwner, public std::enable_shared_from_this<Layer> {
public:
    // Its texture's IsLive() says whether it can still be drawn to and shown.
    struct Drawable {
        std::shared_ptr<Layer> layer;
        graphics::VulkanSwapchain::Frame frame;
        std::shared_ptr<Texture> texture;
        // Drawn at this size apart from the window's image, and scaled into it when presented.
        bool scaled = false;
        std::uint64_t present_at_ns = 0;
        std::uint64_t min_interval_ns = 0;
        // The frame generated between the last one and this, shown half a frame before it.
        std::shared_ptr<Drawable> generated;
        // This is such a frame: counted apart from real ones in the frame report.
        bool is_generated = false;
        std::vector<std::function<void(bool shown)>> presented;
        std::atomic<double> presented_time{0};
        mutable std::atomic<bool> returned{false};
        bool queued = false;
        bool taken = false;

        ~Drawable();
    };

    // A drawable can keep the layer alive past `window`: Close() first.
    static Result<std::shared_ptr<Layer>> Create(std::shared_ptr<Device> device, SDL_Window* window);
    // Gives up the window. No drawables after this, and presenting one fails.
    void Close();

    void SetDrawableSize(std::uint32_t width, std::uint32_t height);

    // Null while the window has no area. With `wait` false it never blocks:
    // null also when no image is free right now.
    Result<std::shared_ptr<Drawable>> NextDrawable(bool wait = true);
    // For a generated frame, from a commit that holds the layer: null instead of waiting or rebuilding.
    std::shared_ptr<Drawable> SpareDrawable();
    // `drawable` was acquired but will never be presented.
    void Abandon(const Drawable& drawable);

    std::unique_lock<std::recursive_mutex> Hold() override { return std::unique_lock(lock_); }
    bool IsLive(std::uint64_t generation) override;
    void Waited(VkSemaphore acquired, VkSemaphore timeline, std::uint64_t value) override;
    bool Copyable() override { return copyable_.load(std::memory_order_relaxed); }
    // Shaders can read and write the swapchain's images, unscaled drawables only.
    bool ShaderAccess() const { return shader_access_.load(std::memory_order_relaxed); }
    // After the submit that signals the drawable's `rendered` semaphore.
    Result<void> Present(const Drawable& drawable);
    static Result<void> QueuePresent(std::shared_ptr<Drawable> drawable);
    static void DrainPresents();
    static void DrainFrames();
    static bool OnPresentThread();
    static void AwaitTaken(const Drawable& drawable);

private:
    Layer() = default;
    void DrawOverlay(graphics::VulkanSwapchain::Frame& frame, const graphics::OverlayFrame& overlay);
    std::shared_ptr<Drawable> Wrap(const graphics::VulkanSwapchain::Frame& frame);
    // Where frame is drawn when the client's drawableSize differs from the window's fixed size.
    std::optional<graphics::PresentScaler::Target> ScaledTarget(const graphics::VulkanSwapchain::Frame& frame);
    bool MayBlockOnAcquire();
    void Return(const Drawable& drawable);

    std::shared_ptr<Device> device_;
    std::recursive_mutex lock_;
    std::unique_ptr<graphics::VulkanSwapchain> swapchain_;
    std::unique_ptr<graphics::OverlayCompositor> overlay_;
    std::unique_ptr<graphics::PresentScaler> scaler_;
    SDL_Window* window_ = nullptr;
    bool overlay_failed_ = false;
    bool scaler_failed_ = false;
    // The swapchain's images take transfers; set as each is wrapped.
    std::atomic<bool> copyable_{false};
    std::atomic<bool> shader_access_{false};

    std::mutex held_lock_;
    std::condition_variable held_changed_;
    std::uint64_t held_generation_ = 0;
    std::uint32_t held_ = 0;
};

// Starts a new [frames] window now, so the next one leaves out what came before
// (the load into a game).
void RestartFrameReport();

}

#endif
