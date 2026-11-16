// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/metal/layer.h"

#include <pthread.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <utility>

#include "command_state.h"
#include "nightcap/graphics/chrome_trace_writer.h"

namespace nightcap::metal {
namespace {

void RecordProfiledFrame(graphics::ChromeTraceWriter* trace, std::uint64_t present_start_ns) {
  static std::atomic<std::uint64_t> previous_start_ns{0};
  static graphics::FrameCpuSampler cpu_sampler;
  const std::uint64_t previous = previous_start_ns.exchange(present_start_ns, std::memory_order_relaxed);
  if (previous != 0 && present_start_ns > previous) {
    trace->Counter("frame interval (ms)", present_start_ns, static_cast<double>(present_start_ns - previous) / 1e6);
  }
  trace->Counter("draws", present_start_ns, static_cast<double>(DrawCounter().exchange(0, std::memory_order_relaxed)));
  graphics::FrameCpuSample cpu;
  if (cpu_sampler.Sample(static_cast<std::uint64_t>(pthread_self()), graphics::TraceThreadCpuNanos(),
                         graphics::TraceProcessCpuNanos(), &cpu)) {
    trace->Counter("process cpu (ms)", present_start_ns, cpu.process_ms);
    if (cpu.has_thread) trace->Counter("present thread cpu (ms)", present_start_ns, cpu.thread_ms);
  }
}

void SummarizeFrame(std::uint64_t now_ns) {
  constexpr std::uint64_t kWindowNs = 60'000'000'000ULL;
  static std::mutex lock;
  static std::array<std::uint32_t, 101> histogram{};
  static std::uint64_t previous_ns = 0, window_start_ns = 0, frames = 0, slow = 0, hitches = 0;
  static double worst_ms = 0;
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
        std::snprintf(text.data(), text.size(), "<%zums", i + 1);
        return text;
      }
    }
    std::snprintf(text.data(), text.size(), ">=%zums", histogram.size() - 1);
    return text;
  };
  const double seconds = static_cast<double>(now_ns - window_start_ns) / 1e9;
  std::fprintf(stderr, "[frames] %.0fs: %llu frames, %.0f fps, p50 %s p99 %s, over 12.5ms %.1f%%, over 33ms %llu, worst %.0fms\n",
               seconds, static_cast<unsigned long long>(frames), static_cast<double>(frames) / seconds, percentile(0.5).data(),
               percentile(0.99).data(), 100.0 * static_cast<double>(slow) / static_cast<double>(frames),
               static_cast<unsigned long long>(hitches), worst_ms);
  histogram.fill(0);
  window_start_ns = now_ns;
  frames = slow = hitches = 0;
  worst_ms = 0;
}

}

Result<std::shared_ptr<Layer>> Layer::Create(std::shared_ptr<Device> device, SDL_Window* window) {
  if (window == nullptr) return fail("a Metal layer needs a window");
  NIGHTCAP_TRY(swapchain, graphics::VulkanSwapchain::Create(device->vulkan(), window));
  if (!FindMetalFormat(swapchain->format())) {
    return fail("the window's surface format " + std::to_string(swapchain->format()) + " has no Metal pixel format");
  }
  std::shared_ptr<Layer> out(new Layer());
  out->window_ = window;
  out->device_ = std::move(device);
  out->swapchain_ = std::move(swapchain);
  return out;
}

void Layer::Close() {
  const std::lock_guard guard(lock_);
  // The swapchain waits for the device to go idle, which needs the queue.
  const std::lock_guard queue(device_->queue_lock());
  overlay_.reset();
  swapchain_.reset();
  window_ = nullptr;
}

void Layer::SetDrawableSize(std::uint32_t width, std::uint32_t height) {
  const std::lock_guard guard(lock_);
  if (swapchain_ != nullptr) swapchain_->SetPixelSize(width, height);
}

Result<std::shared_ptr<Layer::Drawable>> Layer::NextDrawable() {
  graphics::TraceScope scope(graphics::ActiveProfileTrace(), "next drawable", "present");
  const std::lock_guard guard(lock_);
  if (swapchain_ == nullptr) return std::shared_ptr<Drawable>();
  NIGHTCAP_TRY(frame, swapchain_->Acquire());
  if (!frame) return std::shared_ptr<Drawable>();
  auto drawable = std::make_shared<Drawable>();
  drawable->layer = shared_from_this();
  drawable->frame = *frame;
  drawable->texture = Texture::WrapSwapchainImage(frame->image, frame->view, frame->acquired, *FindMetalFormat(frame->format),
                                                  frame->extent, drawable->layer, frame->generation);
  return drawable;
}

bool Layer::IsLive(std::uint64_t generation) {
  const std::lock_guard guard(lock_);
  return swapchain_ != nullptr && generation == swapchain_->generation();
}

Result<void> Layer::Present(const Drawable& drawable) {
  graphics::ChromeTraceWriter* const trace = graphics::ActiveProfileTrace();
  const std::uint64_t presented_ns = graphics::TraceClockNanos();
  SummarizeFrame(presented_ns);
  if (trace != nullptr) RecordProfiledFrame(trace, presented_ns);
  graphics::TraceScope scope(trace, "present drawable", "present");
  const std::lock_guard guard(lock_);
  if (!drawable.texture->IsLive()) return fail("the drawable's image is gone");
  const std::lock_guard queue(device_->queue_lock());
  graphics::VulkanSwapchain::Frame frame = drawable.frame;
  if (!overlay_failed_) {
    if (const std::shared_ptr<graphics::OverlaySource> shown = graphics::OverlayCompositor::Showing(window_, frame.extent)) {
      DrawOverlay(frame, *shown);
    }
  }
  return swapchain_->Present(frame);
}

void Layer::DrawOverlay(graphics::VulkanSwapchain::Frame& frame, graphics::OverlaySource& source) {
  if (overlay_ == nullptr) {
    Result<std::unique_ptr<graphics::OverlayCompositor>> made = graphics::OverlayCompositor::Create(device_->vulkan());
    if (!made) {
      std::fprintf(stderr, "[nightcap] overlay off: %s\n", made.error().message.c_str());
      overlay_failed_ = true;
      return;
    }
    overlay_ = std::move(*made);
  }
  if (Result<VkSemaphore> drawn = overlay_->Draw(frame, source)) {
    frame.rendered = *drawn;
  } else {
    std::fprintf(stderr, "[nightcap] overlay off: %s\n", drawn.error().message.c_str());
    overlay_.reset();
    overlay_failed_ = true;
  }
}

}  // namespace nightcap::metal
