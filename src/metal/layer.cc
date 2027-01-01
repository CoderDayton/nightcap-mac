// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/metal/layer.h"

#include <pthread.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <string>
#include <utility>
#include <vector>

#include "command_state.h"
#include "present_pacing.h"
#include "render_scale.h"
#include "nightcap/graphics/pacing.h"
#include "nightcap/graphics/surface_commits.h"
#include "nightcap/graphics/vulkan_present_mode.h"
#include "nightcap/perf/trace.h"

namespace nightcap::metal {
namespace {

void RecordProfiledFrame(perf::TraceWriter* trace, std::uint64_t present_start_ns) {
    static std::atomic<std::uint64_t> previous_start_ns{0};
    static perf::FrameCpuSampler cpu_sampler;
    const std::uint64_t previous = previous_start_ns.exchange(present_start_ns, std::memory_order_relaxed);
    if (previous != 0 && present_start_ns > previous) {
        trace->Counter("frame interval (ms)", present_start_ns, static_cast<double>(present_start_ns - previous) / 1e6);
    }
    trace->Counter("draws", present_start_ns,
                   static_cast<double>(DrawCounter().exchange(0, std::memory_order_relaxed)));
    perf::FrameCpuSample cpu;
    if (cpu_sampler.Sample(static_cast<std::uint64_t>(pthread_self()), perf::TraceThreadCpuNanos(),
                           perf::TraceProcessCpuNanos(), &cpu)) {
        trace->Counter("process cpu (ms)", present_start_ns, cpu.process_ms);
        if (cpu.has_thread) trace->Counter("present thread cpu (ms)", present_start_ns, cpu.thread_ms);
    }
}

struct FrameWindow {
    std::mutex lock;
    std::array<std::uint32_t, 101> histogram{};
    std::uint64_t previous_ns = 0, window_start_ns = 0, frames = 0, slow = 0, hitches = 0;
    double worst_ms = 0;

    void Clear(std::uint64_t start_ns) {
        histogram.fill(0);
        window_start_ns = start_ns;
        frames = slow = hitches = 0;
        worst_ms = 0;
    }
};

FrameWindow& Window() {
    static auto* const window = new FrameWindow;
    return *window;
}

void SummarizeFrame(std::uint64_t now_ns) {
    constexpr std::uint64_t kWindowNs = 60'000'000'000ULL;
    FrameWindow& w = Window();
    auto& [lock, histogram, previous_ns, window_start_ns, frames, slow, hitches, worst_ms] = w;
    const std::lock_guard guard(lock);
    if (previous_ns == 0) {
        previous_ns = window_start_ns = now_ns;
        return;
    }
    const double ms = static_cast<double>(now_ns - previous_ns) / 1e6;
    previous_ns = now_ns;
    ++frames;
    ++histogram[std::min<std::size_t>(static_cast<std::size_t>(ms), 100)];
    if (ms > 12.5) ++slow;
    if (ms > 33.4) ++hitches;
    worst_ms = std::max(worst_ms, ms);
    if (now_ns - window_start_ns < kWindowNs) return;
    const auto percentile = [&](double p) {
        const auto target = static_cast<std::uint64_t>(p * static_cast<double>(frames));
        std::uint64_t seen = 0;
        std::array<char, 16> text{};
        for (std::size_t i = 0; i + 1 < histogram.size(); ++i) {
            seen += histogram[i];
            if (seen > target) {
                std::snprintf(text.data(), text.size(), "<%ums", static_cast<unsigned char>(i + 1));
                return text;
            }
        }
        std::snprintf(text.data(), text.size(), ">=%ums", static_cast<unsigned char>(histogram.size() - 1));
        return text;
    };
    const double seconds = static_cast<double>(now_ns - window_start_ns) / 1e9;
    std::fprintf(
        stderr,
        "[frames] %.0fs: %llu frames, %.0f fps, p50 %s p99 %s, over 12.5ms %.1f%%, over 33ms %llu, worst %.0fms\n",
        seconds, static_cast<unsigned long long>(frames), static_cast<double>(frames) / seconds, percentile(0.5).data(),
        percentile(0.99).data(), 100.0 * static_cast<double>(slow) / static_cast<double>(frames),
        static_cast<unsigned long long>(hitches), worst_ms);
    const EncodeCounts c = EncodeTotalsNow().Take();
    const auto per = [&](std::uint64_t n) { return static_cast<double>(n) / static_cast<double>(frames); };
    std::fprintf(stderr,
                 "[encode] per frame: %.0f draws (%.0f depth-only), %.1f passes (%.1f depth-only) %.1f splits, "
                 "state %.0f sent %.0f skipped, sets %.0f bound "
                 "%.0f skipped %.1f written (%llu cached), pushes %.0f sent %.0f skipped, "
                 "%.0f with a buffer-set bind (%.0f buffer-set binds)\n",
                 per(c.draws), per(c.depth_draws), per(c.passes), per(c.depth_passes), per(c.splits),
                 per(c.state_calls), per(c.state_skipped), per(c.set_binds), per(c.set_skipped), per(c.set_writes),
                 static_cast<unsigned long long>(CachedDescriptorSets()), per(c.pushes), per(c.push_skipped),
                 per(c.pushes_with_buffer_set), per(c.buffer_set_binds));
    if (const std::optional<EncodeThreadCost> thread = TakeEncodeThreadCost()) {
        std::fprintf(stderr, "[encode] thread per frame: replay %.0fus, throttled %.0fus, peak backlog %llu chunks\n",
                     per(thread->replay_ns) / 1e3, per(thread->throttled_ns) / 1e3,
                     static_cast<unsigned long long>(thread->peak_backlog));
    }
    graphics::DriverWaits& waits = graphics::DriverWaitTotals();
    const auto us = [&](std::atomic<std::uint64_t>& ns) {
        return per(ns.exchange(0, std::memory_order_relaxed)) / 1e3;
    };
    const double acquire_us = us(waits.acquire_ns), submit_us = us(waits.submit_ns), present_us = us(waits.present_ns);
    std::fprintf(stderr, "[driver] per frame: acquire %.0fus, submit %.0fus, present %.0fus, frame %.0fus\n",
                 acquire_us, submit_us, present_us, 1e6 * seconds / static_cast<double>(frames));
    w.Clear(now_ns);
}

thread_local bool t_present_thread = false;

class Presenter final {
public:
    static Presenter& Get() {
        static auto* const presenter = new Presenter();
        return *presenter;
    }

    Result<void> Queue(std::shared_ptr<Layer::Drawable> drawable) {
        std::unique_lock guard(lock_);
        if (pending_ != nullptr && !stopped_) {
            const graphics::pacing::Timed timed(graphics::pacing::Wait::kPresentQueue);
            changed_.wait(guard, [&] { return pending_ == nullptr || stopped_; });
        }
        if (!stopped_) {
            pending_ = std::move(drawable);
            pending_->queued = true;
            queued_ns_ = graphics::pacing::Now();
        }
        changed_.notify_all();
        return std::exchange(failure_, Result<void>{});
    }

    void Drain() {
        std::unique_lock guard(lock_);
        changed_.wait(guard, [&] { return (pending_ == nullptr && !busy_) || stopped_; });
    }

    void AwaitTaken(const Layer::Drawable& drawable) {
        std::unique_lock guard(lock_);
        changed_.wait(guard, [&] { return !drawable.queued || drawable.taken || stopped_; });
    }

private:
    Presenter() {
        std::atexit([] { Get().Stop(); });
        thread_ = std::thread([this] { Run(); });
    }

    void Stop() {
        {
            const std::lock_guard guard(lock_);
            stopped_ = true;
            pending_.reset();
        }
        changed_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

    void Run() {
        pthread_setname_np(pthread_self(), "nightcap-present");
        t_present_thread = true;
        for (;;) {
            std::shared_ptr<Layer::Drawable> drawable;
            std::uint64_t queued_ns = 0;
            {
                std::unique_lock guard(lock_);
                changed_.wait(guard, [&] { return pending_ != nullptr || stopped_; });
                if (stopped_) return;
                drawable = std::move(pending_);
                drawable->taken = true;
                queued_ns = queued_ns_;
                busy_ = true;
                changed_.notify_all();
                std::uint64_t due_ns = drawable->present_at_ns;
                const std::uint64_t now_ns = graphics::pacing::Now();
                if (drawable->min_interval_ns > 0) {
                    due_ns = pacer_.Due(due_ns, drawable->min_interval_ns, queued_ns, last_present_ns_);
                } else {
                    pacer_.Reset();
                }
                if (due_ns > now_ns) {
                    const auto until = std::chrono::steady_clock::now() +
                                       std::chrono::nanoseconds(std::min(due_ns - now_ns, kLongestHoldNs));
                    changed_.wait_until(guard, until, [&] { return stopped_; });
                    if (stopped_) return;
                }
            }
            const std::uint64_t started_ns = graphics::pacing::Now();
            std::uint64_t handed_ns = started_ns;
            Result<void> shown = drawable->layer->Present(*drawable, &handed_ns);
            const std::uint64_t shown_ns = graphics::pacing::Now();
            // Leave out only what the present call costs every time: counting that lowers the paced rate, and leaving
            // out a one-off slow call lets the next frame come early.
            const std::uint64_t call_ns = shown_ns - handed_ns;
            last_present_ns_ = shown_ns - std::min(call_ns, last_call_ns_);
            last_call_ns_ = call_ns;
            graphics::pacing::Presented(queued_ns, started_ns, shown_ns);
            for (const std::function<void(bool)>& handler : std::exchange(drawable->presented, {}))
                handler(static_cast<bool>(shown));
            if (!shown) std::fprintf(stderr, "  [metal] present: %s\n", shown.error().message.c_str());
            drawable.reset();
            {
                const std::lock_guard guard(lock_);
                busy_ = false;
                if (!shown && failure_) failure_ = std::move(shown);
            }
            changed_.notify_all();
        }
    }

    std::mutex lock_;
    std::condition_variable changed_;
    static constexpr std::uint64_t kLongestHoldNs = 100'000'000;
    std::shared_ptr<Layer::Drawable> pending_;
    std::uint64_t queued_ns_ = 0;
    std::uint64_t last_present_ns_ = 0;
    std::uint64_t last_call_ns_ = 0;
    PresentPacer pacer_;
    Result<void> failure_;
    bool busy_ = false;
    bool stopped_ = false;
    std::thread thread_;
};

}

Result<void> Layer::QueuePresent(std::shared_ptr<Drawable> drawable) {
    return Presenter::Get().Queue(std::move(drawable));
}
void Layer::DrainPresents() { Presenter::Get().Drain(); }
bool Layer::OnPresentThread() { return t_present_thread; }
void Layer::DrainFrames() {
    if (OnPresentThread()) return;
    DrainEncodeThread();
    DrainPresents();
}
void Layer::AwaitTaken(const Drawable& drawable) { Presenter::Get().AwaitTaken(drawable); }

Result<std::shared_ptr<Layer>> Layer::Create(std::shared_ptr<Device> device, SDL_Window* window,
                                             const graphics::VulkanSwapchain::SurfaceTarget* target, bool opaque) {
    if (window == nullptr) return fail("a Metal layer needs a window");
    NIGHTCAP_TRY(swapchain, graphics::VulkanSwapchain::Create(device->vulkan(), window, target, opaque));
    if (!FindMetalFormat(swapchain->format())) {
        return fail("the window's surface format " + std::to_string(swapchain->format()) +
                    " has no Metal pixel format");
    }
    std::shared_ptr<Layer> out(new Layer());
    out->window_ = window;
    out->device_ = std::move(device);
    swapchain->SetSubmitLock(&out->device_->queue_lock());
    out->swapchain_ = std::move(swapchain);
    if (target != nullptr) return out;
    graphics::WindowSurfaceCommits().SetSettler(
        [](void* context, std::uint64_t timeout_ns) {
            return static_cast<graphics::VulkanSwapchain*>(context)->SettleDrawn(timeout_ns);
        },
        out->swapchain_.get());
    return out;
}

void Layer::Close() {
    DrainEncodeThread();
    DrainPresents();
    const std::lock_guard guard(lock_);
    overlay_.reset();
    {
        const std::lock_guard queue(device_->queue_lock());
        scaler_.reset();
    }
    swapchain_.reset();
    window_ = nullptr;
}

void Layer::SetDrawableSize(std::uint32_t width, std::uint32_t height) {
    NoteScreenSize(width, height);
    const std::lock_guard guard(lock_);
    if (swapchain_ != nullptr) swapchain_->SetPixelSize(width, height);
}

Layer::Drawable::~Drawable() {
    if (layer != nullptr) layer->Return(*this);
}

Result<std::shared_ptr<Layer::Drawable>> Layer::NextDrawable(bool wait) {
    perf::TraceScope scope(perf::ActiveProfileTrace(), "next drawable", "present");
    const graphics::pacing::Timed timed(graphics::pacing::Wait::kDrawable);
    using Clock = std::chrono::steady_clock;
    const Clock::time_point deadline =
        Clock::now() + std::chrono::nanoseconds(graphics::VulkanSwapchain::kAcquireTimeoutNs);
    bool rebuilding = false;
    {
        const std::lock_guard guard(lock_);
        rebuilding = swapchain_ != nullptr && swapchain_->stale();
    }
    if (rebuilding) DrainFrames();
    for (;;) {
        std::uint32_t limit = 0;
        {
            const std::lock_guard guard(lock_);
            if (swapchain_ == nullptr) return std::shared_ptr<Drawable>();
            const auto left = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - Clock::now()).count();
            const bool may_block = MayBlockOnAcquire();
            const std::uint64_t wait_ns = wait && may_block && left > 0 ? static_cast<std::uint64_t>(left) : 0;
            NIGHTCAP_TRY(frame, swapchain_->Acquire(wait_ns));
            if (frame) return Wrap(*frame);
            if (!wait) return std::shared_ptr<Drawable>();
            if (may_block || left <= 0) {
                if (Clock::now() >= deadline) {
                    std::fprintf(
                        stderr, "  [metal] nextDrawable: no image within %llu ms\n",
                        static_cast<unsigned long long>(graphics::VulkanSwapchain::kAcquireTimeoutNs / 1'000'000));
                }
                return std::shared_ptr<Drawable>();
            }
            limit = swapchain_->hold_limit();
        }
        std::unique_lock held(held_lock_);
        held_changed_.wait_until(held, deadline, [&] { return held_ < limit; });
    }
}

bool Layer::MayBlockOnAcquire() {
    const std::lock_guard held(held_lock_);
    if (held_generation_ != swapchain_->generation()) {
        held_generation_ = swapchain_->generation();
        held_ = 0;
    }
    return held_ < swapchain_->hold_limit();
}

std::shared_ptr<Layer::Drawable> Layer::Wrap(const graphics::VulkanSwapchain::Frame& frame) {
    {
        const std::lock_guard held(held_lock_);
        if (held_generation_ != frame.generation) {
            held_generation_ = frame.generation;
            held_ = 0;
        }
        ++held_;
    }
    auto drawable = std::make_shared<Drawable>();
    drawable->layer = shared_from_this();
    drawable->frame = frame;
    VkImage image = frame.image;
    VkImageView view = frame.view;
    VkExtent2D extent = frame.extent;
    if (const std::optional<graphics::PresentScaler::Target> target = ScaledTarget(frame)) {
        image = target->image;
        view = target->view;
        extent = target->extent;
        drawable->scaled = true;
    }
    drawable->texture = Texture::WrapSwapchainImage(image, view, frame.acquired, *FindMetalFormat(frame.format), extent,
                                                    drawable->layer, frame.generation);
    return drawable;
}

std::optional<graphics::PresentScaler::Target> Layer::ScaledTarget(const graphics::VulkanSwapchain::Frame& frame) {
    const VkExtent2D wanted = swapchain_->pixel_size();
    if (scaler_failed_ || wanted.width == 0 || wanted.height == 0 ||
        (wanted.width == frame.extent.width && wanted.height == frame.extent.height)) {
        return std::nullopt;
    }
    if (scaler_ == nullptr) {
        Result<std::unique_ptr<graphics::PresentScaler>> made =
            graphics::PresentScaler::Create(device_->vulkan(), *swapchain_);
        if (!made) {
            std::fprintf(stderr, "  [metal] drawableSize stays the window's: %s\n", made.error().message.c_str());
            scaler_failed_ = true;
            return std::nullopt;
        }
        scaler_ = std::move(*made);
        std::fprintf(stderr,
                     "  [metal] the window fixes its size; drawables are drawn at %ux%u and scaled into %ux%u, one "
                     "extra image per window image\n",
                     wanted.width, wanted.height, frame.extent.width, frame.extent.height);
    }
    Result<graphics::PresentScaler::Target> target = scaler_->TargetFor(frame, wanted);
    if (!target) {
        std::fprintf(stderr, "  [metal] drawableSize stays the window's: %s\n", target.error().message.c_str());
        scaler_failed_ = true;
        return std::nullopt;
    }
    return *target;
}

void Layer::Return(const Drawable& drawable) {
    if (drawable.returned.exchange(true)) return;
    {
        const std::lock_guard held(held_lock_);
        if (drawable.frame.generation != held_generation_ || held_ == 0) return;
        --held_;
    }
    held_changed_.notify_all();
}

bool Layer::IsLive(std::uint64_t generation) {
    const std::lock_guard guard(lock_);
    return swapchain_ != nullptr && generation == swapchain_->generation();
}

void Layer::Waited(VkSemaphore acquired, VkSemaphore timeline, std::uint64_t value, std::weak_ptr<const void> owner) {
    const std::lock_guard guard(lock_);
    if (swapchain_ != nullptr) swapchain_->NoteWaited(acquired, timeline, value, std::move(owner));
}

Result<void> Layer::Present(const Drawable& drawable, std::uint64_t* handed_ns) {
    perf::TraceWriter* const trace = perf::ActiveProfileTrace();
    const std::uint64_t presented_ns = perf::TraceClockNanos();
    SummarizeFrame(presented_ns);
    if (trace != nullptr) RecordProfiledFrame(trace, presented_ns);
    perf::TraceScope scope(trace, "present drawable", "present");
    scope.Arg("width", drawable.frame.extent.width);
    scope.Arg("height", drawable.frame.extent.height);
    const std::lock_guard guard(lock_);
    struct Returned {
        Layer* layer;
        const Drawable& drawable;
        ~Returned() { layer->Return(drawable); }
    } returned{this, drawable};
    if (!drawable.texture->IsLive()) return fail("the drawable's image is gone");
    graphics::VulkanSwapchain::Frame frame = drawable.frame;
    const std::span<const VkCommandBuffer> overlay =
        drawable.scaled ? OverlayFor(frame) : std::span<const VkCommandBuffer>{};
    const std::lock_guard queue(device_->queue_lock());
    if (drawable.scaled) {
        Result<VkSemaphore> scaled =
            scaler_ != nullptr ? scaler_->Scale(frame, overlay) : fail("the scaler was dropped");
        if (!overlay.empty())
            overlay_->Submitted(frame.index, scaled ? std::optional(scaler_->LastUse(frame.index)) : std::nullopt);
        if (scaled) {
            frame.rendered = *scaled;
        } else {
            // The image is still presented, unscaled, so it goes back to the swapchain. Later drawables take the
            // window's size instead of failing every frame.
            std::fprintf(stderr, "  [metal] scaling the drawable: %s\n", scaled.error().message.c_str());
            if (scaler_ != nullptr) scaler_failed_ = true;
        }
    } else if (scaler_ != nullptr) {
        // Back at the window's size: free the scaler's images. Waits for the queue once.
        scaler_.reset();
    }
    if (handed_ns != nullptr) *handed_ns = graphics::pacing::Now();
    return swapchain_->Present(frame);
}

std::span<const VkCommandBuffer> Layer::PrepareOverlay(const Drawable& drawable) {
    const std::lock_guard guard(lock_);
    // A scaled one gets its overlay after the scaling, in Present.
    if (drawable.scaled || !drawable.texture->IsLive()) return {};
    return OverlayFor(drawable.frame);
}

void Layer::OverlaySubmitted(const Drawable& drawable, std::optional<graphics::GpuUse> use) {
    const std::lock_guard guard(lock_);
    if (overlay_ != nullptr) overlay_->Submitted(drawable.frame.index, std::move(use));
}

std::span<const VkCommandBuffer> Layer::OverlayFor(const graphics::VulkanSwapchain::Frame& frame) {
    if (overlay_failed_) return {};
    std::shared_ptr<const graphics::OverlayFrame> shown = graphics::OverlayCompositor::Showing(window_, frame.extent);
    if (shown == nullptr) return {};
    if (overlay_ == nullptr) {
        Result<std::unique_ptr<graphics::OverlayCompositor>> made =
            graphics::OverlayCompositor::Create(device_->vulkan());
        if (!made) {
            std::fprintf(stderr, "[nightcap] overlay off: %s\n", made.error().message.c_str());
            overlay_failed_ = true;
            return {};
        }
        overlay_ = std::move(*made);
    }
    Result<std::span<const VkCommandBuffer>> commands = overlay_->Prepare(frame, std::move(shown));
    if (commands) return *commands;
    // Kept until Close: another drawable's commands from it may be waiting to be submitted.
    std::fprintf(stderr, "[nightcap] overlay off: %s\n", commands.error().message.c_str());
    overlay_failed_ = true;
    return {};
}

void RestartFrameReport() {
    FrameWindow& w = Window();
    const std::lock_guard guard(w.lock);
    w.Clear(w.previous_ns);
    (void)EncodeTotalsNow().Take();
    (void)TakeEncodeThreadCost();
    graphics::DriverWaits& waits = graphics::DriverWaitTotals();
    for (std::atomic<std::uint64_t>* ns : {&waits.acquire_ns, &waits.submit_ns, &waits.present_ns}) {
        ns->store(0, std::memory_order_relaxed);
    }
}

}  // namespace nightcap::metal
