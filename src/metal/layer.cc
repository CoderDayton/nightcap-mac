// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/metal/layer.h"

#include <pthread.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <utility>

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
  graphics::FrameCpuSample cpu;
  if (cpu_sampler.Sample(static_cast<std::uint64_t>(pthread_self()), graphics::TraceThreadCpuNanos(),
                         graphics::TraceProcessCpuNanos(), &cpu)) {
    trace->Counter("process cpu (ms)", present_start_ns, cpu.process_ms);
    if (cpu.has_thread) trace->Counter("present thread cpu (ms)", present_start_ns, cpu.thread_ms);
  }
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
  if (trace != nullptr) RecordProfiledFrame(trace, graphics::TraceClockNanos());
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
