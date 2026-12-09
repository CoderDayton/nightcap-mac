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
    std::uint64_t previous_ns = 0, window_start_ns = 0, frames = 0, slow = 0, hitches = 0, generated = 0;
    double worst_ms = 0;

    void Clear(std::uint64_t start_ns) {
        histogram.fill(0);
        window_start_ns = start_ns;
        frames = slow = hitches = generated = 0;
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
    auto& [lock, histogram, previous_ns, window_start_ns, frames, slow, hitches, generated, worst_ms] = w;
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
        "[frames] %.0fs: %llu frames, %.0f fps, p50 %s p99 %s, over 12.5ms %.1f%%, over 33ms %llu, worst %.0fms, "
        "%llu generated between them\n",
        seconds, static_cast<unsigned long long>(frames), static_cast<double>(frames) / seconds, percentile(0.5).data(),
        percentile(0.99).data(), 100.0 * static_cast<double>(slow) / static_cast<double>(frames),
        static_cast<unsigned long long>(hitches), worst_ms, static_cast<unsigned long long>(generated));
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
            const std::uint64_t now_ns = graphics::pacing::Now();
            if (graphics::FrameGenerationOn() && queued_ns_ != 0 && now_ns - queued_ns_ < kLongestHoldNs) {
                const std::uint64_t gap = now_ns - queued_ns_;
                interval_ns_ = interval_ns_ == 0 ? gap : (interval_ns_ * 7 + gap) / 8;
            }
            queued_ns_ = now_ns;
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
            std::uint64_t half_frame_ns = 0;
            {
                std::unique_lock guard(lock_);
                changed_.wait(guard, [&] { return pending_ != nullptr || stopped_; });
                if (stopped_) return;
                drawable = std::move(pending_);
                drawable->taken = true;
                queued_ns = queued_ns_;
                half_frame_ns = std::min(interval_ns_ / 2, kLongestHoldNs);
                busy_ = true;
                changed_.notify_all();
                std::uint64_t due_ns = drawable->present_at_ns;
                if (drawable->min_interval_ns > 0 && last_present_ns_ > 0) {
                    due_ns = std::max(due_ns, last_present_ns_ + drawable->min_interval_ns);
                }
                // The generated frame goes half a frame early, so the real one keeps its time.
                if (drawable->generated != nullptr) due_ns -= std::min(due_ns, half_frame_ns);
                const std::uint64_t now_ns = graphics::pacing::Now();
                if (due_ns > now_ns) {
                    const auto until = std::chrono::steady_clock::now() +
                                       std::chrono::nanoseconds(std::min(due_ns - now_ns, kLongestHoldNs));
                    changed_.wait_until(guard, until, [&] { return stopped_; });
                    if (stopped_) return;
                }
            }
            std::uint64_t generated_ns = 0;
            std::uint64_t generated_call_ns = 0;
            if (const std::shared_ptr<Layer::Drawable> generated = std::exchange(drawable->generated, nullptr)) {
                // Counted from the call's return, its own time (about 0.4 ms)
                // went to every generated-to-real gap and came off the next.
                const auto real_at = std::chrono::steady_clock::now() + std::chrono::nanoseconds(half_frame_ns);
                if (pair_report_.on) generated_ns = graphics::pacing::Now();
                if (Result<void> early = drawable->layer->Present(*generated); !early) {
                    std::fprintf(stderr, "  [metal] present generated frame: %s\n", early.error().message.c_str());
                }
                if (pair_report_.on) generated_call_ns = graphics::pacing::Now() - generated_ns;
                std::unique_lock guard(lock_);
                changed_.wait_until(guard, real_at, [&] { return stopped_; });
                if (stopped_) return;
            }
            const std::uint64_t started_ns = graphics::pacing::Now();
            if (generated_ns != 0) pair_report_.Add(generated_call_ns, started_ns - generated_ns, half_frame_ns);
            Result<void> shown = drawable->layer->Present(*drawable);
            // afterMinimumDuration counts from when the last frame was shown, the time presentedTime reports.
            const std::uint64_t shown_ns = graphics::pacing::Now();
            last_present_ns_ = shown_ns;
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

    // NIGHTCAP_FRAMEGEN_PACING=1: per 600 generated-then-real pairs, how long
    // presenting the generated frame took and the gap to the real one.
    struct PairReport {
        bool on = std::getenv("NIGHTCAP_FRAMEGEN_PACING") != nullptr;
        std::vector<std::uint64_t> calls, gaps;
        std::uint64_t half_sum = 0, ate_half = 0;

        void Add(std::uint64_t call, std::uint64_t gap, std::uint64_t half) {
            calls.push_back(call);
            gaps.push_back(gap);
            half_sum += half;
            if (call >= half) ++ate_half;
            if (calls.size() < 600) return;
            const auto at = [](std::vector<std::uint64_t>& v, double q) {
                std::ranges::sort(v);
                return static_cast<double>(v[static_cast<std::size_t>(q * static_cast<double>(v.size() - 1))]) / 1e3;
            };
            const double n = static_cast<double>(calls.size());
            std::fprintf(stderr,
                         "[framegen] pairs: half frame %.0fus; generated present %.0f/%.0f/%.0fus (p50/p90/worst), "
                         "%llu took the whole half; generated->real %.0f/%.0f/%.0fus (p10/p50/p90)\n",
                         static_cast<double>(half_sum) / n / 1e3, at(calls, 0.5), at(calls, 0.9), at(calls, 1.0),
                         static_cast<unsigned long long>(ate_half), at(gaps, 0.1), at(gaps, 0.5), at(gaps, 0.9));
            calls.clear();
            gaps.clear();
            half_sum = ate_half = 0;
        }
    };
    PairReport pair_report_;

    std::mutex lock_;
    std::condition_variable changed_;
    static constexpr std::uint64_t kLongestHoldNs = 100'000'000;
    std::shared_ptr<Layer::Drawable> pending_;
    std::uint64_t queued_ns_ = 0;
    // Between real frames, smoothed; kept only with frame generation on.
    std::uint64_t interval_ns_ = 0;
    std::uint64_t last_present_ns_ = 0;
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

Result<std::shared_ptr<Layer>> Layer::Create(std::shared_ptr<Device> device, SDL_Window* window) {
    if (window == nullptr) return fail("a Metal layer needs a window");
    NIGHTCAP_TRY(swapchain, graphics::VulkanSwapchain::Create(device->vulkan(), window));
    if (!FindMetalFormat(swapchain->format())) {
        return fail("the window's surface format " + std::to_string(swapchain->format()) +
                    " has no Metal pixel format");
    }
    std::shared_ptr<Layer> out(new Layer());
    out->window_ = window;
    out->device_ = std::move(device);
    swapchain->SetSubmitLock(&out->device_->queue_lock());
    out->swapchain_ = std::move(swapchain);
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
    {
        const std::lock_guard queue(device_->queue_lock());
        overlay_.reset();
        scaler_.reset();
    }
    swapchain_.reset();
    window_ = nullptr;
}

void Layer::SetDrawableSize(std::uint32_t width, std::uint32_t height) {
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

std::shared_ptr<Layer::Drawable> Layer::SpareDrawable() {
    const std::lock_guard guard(lock_);
    if (swapchain_ == nullptr || swapchain_->stale()) return nullptr;
    // A rebuild would free the images this commit's commands use.
    Result<std::optional<graphics::VulkanSwapchain::Frame>> frame = swapchain_->Acquire(0, false);
    if (!frame || !*frame) return nullptr;
    return Wrap(**frame);
}

void Layer::Abandon(const Drawable& drawable) {
    const std::lock_guard guard(lock_);
    if (swapchain_ != nullptr && drawable.frame.generation == swapchain_->generation()) swapchain_->Abandon();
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
    constexpr VkImageUsageFlags kTransfers = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    copyable_.store((swapchain_->usage() & kTransfers) == kTransfers, std::memory_order_relaxed);
    constexpr VkImageUsageFlags kShaders = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    shader_access_.store((swapchain_->usage() & kShaders) == kShaders, std::memory_order_relaxed);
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

void Layer::Waited(VkSemaphore acquired, VkSemaphore timeline, std::uint64_t value) {
    const std::lock_guard guard(lock_);
    if (swapchain_ != nullptr) swapchain_->NoteWaited(acquired, timeline, value);
}

Result<void> Layer::Present(const Drawable& drawable) {
    perf::TraceWriter* const trace = perf::ActiveProfileTrace();
    if (drawable.is_generated) {
        FrameWindow& w = Window();
        const std::lock_guard counted(w.lock);
        ++w.generated;
    } else {
        const std::uint64_t presented_ns = perf::TraceClockNanos();
        SummarizeFrame(presented_ns);
        if (trace != nullptr) RecordProfiledFrame(trace, presented_ns);
    }
    perf::TraceScope scope(trace, "present drawable", "present");
    const std::lock_guard guard(lock_);
    struct Returned {
        Layer* layer;
        const Drawable& drawable;
        ~Returned() { layer->Return(drawable); }
    } returned{this, drawable};
    if (!drawable.texture->IsLive()) return fail("the drawable's image is gone");
    const std::lock_guard queue(device_->queue_lock());
    graphics::VulkanSwapchain::Frame frame = drawable.frame;
    if (drawable.scaled) {
        Result<VkSemaphore> scaled = scaler_ != nullptr ? scaler_->Scale(frame) : fail("the scaler was dropped");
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
    if (!overlay_failed_) {
        if (const std::shared_ptr<const graphics::OverlayFrame> shown =
                graphics::OverlayCompositor::Showing(window_, frame.extent)) {
            DrawOverlay(frame, *shown);
        }
    }
    return swapchain_->Present(frame);
}

void Layer::DrawOverlay(graphics::VulkanSwapchain::Frame& frame, const graphics::OverlayFrame& overlay) {
    if (overlay_ == nullptr) {
        Result<std::unique_ptr<graphics::OverlayCompositor>> made =
            graphics::OverlayCompositor::Create(device_->vulkan());
        if (!made) {
            std::fprintf(stderr, "[nightcap] overlay off: %s\n", made.error().message.c_str());
            overlay_failed_ = true;
            return;
        }
        overlay_ = std::move(*made);
    }
    if (Result<VkSemaphore> drawn = overlay_->Draw(frame, overlay)) {
        frame.rendered = *drawn;
    } else {
        std::fprintf(stderr, "[nightcap] overlay off: %s\n", drawn.error().message.c_str());
        overlay_.reset();
        overlay_failed_ = true;
    }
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
