// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pass_trace.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>

#include "gpu_timing.h"

namespace nightcap::metal {

namespace {

std::atomic<std::uint64_t>& Frames() {
    static std::atomic<std::uint64_t> frames{0};
    return frames;
}

bool Wanted() {
    static const bool wanted = [] {
        const char* value = std::getenv("NIGHTCAP_METAL_PASS_TRACE");
        return value != nullptr && std::strcmp(value, "0") != 0 && *value != '\0';
    }();
    return wanted;
}

constexpr std::size_t kPipelinesShown = 6;
// Two per pass, dispatch or copy; a busier buffer leaves the rest untimed.
constexpr std::uint32_t kStamps = 1024;

void PrintLines(std::uint64_t buffer, const std::vector<std::string>& lines) {
    for (const std::string& line : lines) {
        std::fprintf(stderr, "  [metal] trace buffer %llu %s\n", static_cast<unsigned long long>(buffer), line.c_str());
    }
}

std::string Describe(const char* name, const Attachment& attachment) {
    if (attachment.texture == nullptr) return {};
    std::string out = std::format(" {}={} load{}", name, DescribeTexture(attachment.texture.get()),
                                  static_cast<int>(attachment.load));
    if (attachment.load == LoadAction::kClear) out += std::format(" clear{:g}", attachment.clear[0]);
    if (attachment.resolve_texture != nullptr) out += " resolve->" + DescribeTexture(attachment.resolve_texture.get());
    return out;
}

}  // namespace

void CountTracedFrame() {
    if (Wanted()) Frames().fetch_add(1, std::memory_order_relaxed);
}

std::string DescribeTexture(const Texture* texture) {
    if (texture == nullptr) return "none";
    const TextureDescriptor& d = texture->descriptor();
    const auto id = static_cast<unsigned>((reinterpret_cast<std::uintptr_t>(texture) >> 4) & 0xFFFF);
    std::string out = std::format("#{:04x} {}x{} fmt{}", id, d.width, d.height, d.pixel_format);
    if (d.sample_count > 1) out += std::format(" x{}", d.sample_count);
    if (d.mip_levels > 1) out += std::format(" mips{}", d.mip_levels);
    if (texture->is_drawable()) out += " drawable";
    return out;
}

std::string DescribePipeline(const RenderPipeline& pipeline) {
    const RenderPipelineDescriptor& d = pipeline.descriptor();
    const auto print = [](const std::shared_ptr<Function>& function) {
        return function == nullptr ? std::string("-") : std::format("{:016x}", function->Fingerprint());
    };
    std::string out = d.label.empty() ? std::string() : "'" + d.label + "' ";
    return out + "vs " + print(d.vertex) + " fs " + print(d.fragment);
}

void PassTrace::Decide() {
    decided_ = true;
    if (!Wanted()) return;
    frame_ = Frames().load(std::memory_order_relaxed);
    on_ = frame_ % kPassTraceEvery == kPassTraceEvery / 2;
}

void PassTrace::Begin(const RenderPass& pass) {
    targets_.clear();
    for (std::size_t i = 0; i < pass.colors.size(); ++i) {
        targets_ += Describe(("c" + std::to_string(i)).c_str(), pass.colors[i]);
    }
    targets_ += Describe("depth", pass.depth);
    if (pass.stencil.texture != pass.depth.texture) targets_ += Describe("stencil", pass.stencil);
    draws_ = 0;
    pipelines_.clear();
    more_pipelines_ = 0;
    viewport_.reset();
    scissor_.reset();
    depth_stencil_.reset();
}

void PassTrace::Draw(const RenderPipeline* pipeline, const Viewport& viewport, const VkRect2D& scissor,
                     const DepthStencil* depth_stencil) {
    ++draws_;
    if (std::ranges::find(pipelines_, pipeline) == pipelines_.end()) {
        if (pipelines_.size() < kPipelinesShown) {
            pipelines_.push_back(pipeline);
        } else {
            ++more_pipelines_;
        }
    }
    if (!viewport_) viewport_ = viewport;
    if (!scissor_) scissor_ = scissor;
    if (!depth_stencil_ && depth_stencil != nullptr) depth_stencil_ = *depth_stencil;
}

void PassTrace::End(const std::vector<std::shared_ptr<Texture>>& reads) {
    std::string line = std::format("frame {} pass {}:{} draws {}", frame_, passes_++, targets_, draws_);
    if (viewport_) {
        line += std::format(" viewport {:g},{:g} {:g}x{:g}", viewport_->x, viewport_->y, viewport_->width,
                            viewport_->height);
    }
    if (scissor_) {
        line += std::format(" scissor {},{} {}x{}", scissor_->offset.x, scissor_->offset.y, scissor_->extent.width,
                            scissor_->extent.height);
    }
    if (depth_stencil_) {
        line += std::format(" depth cmp{} write{}", depth_stencil_->depth_compare, depth_stencil_->depth_write ? 1 : 0);
    }
    std::vector<const Texture*> seen;
    for (const std::shared_ptr<Texture>& texture : reads) {
        if (std::ranges::find(seen, texture.get()) != seen.end()) continue;
        seen.push_back(texture.get());
        line += (seen.size() == 1 ? " reads " : ", ") + DescribeTexture(texture.get());
    }
    Push(std::move(line));
    for (const RenderPipeline* pipeline : pipelines_) lines_.push_back("    pipeline " + DescribePipeline(*pipeline));
    if (more_pipelines_ != 0) lines_.push_back(std::format("    and {} more pipelines", more_pipelines_));
}

void PassTrace::Note(std::string line) { Push(std::format("frame {} {}", frame_, line)); }

PassTrace::~PassTrace() {
    if (stamps_ != VK_NULL_HANDLE) vkDestroyQueryPool(device_->device(), stamps_, nullptr);
}

void PassTrace::Push(std::string line) {
    if (stopped_) {
        stopped_->line = lines_.size();
        times_.push_back(*std::exchange(stopped_, std::nullopt));
    }
    lines_.push_back(std::move(line));
}

bool PassTrace::Stamps(VkCommandBuffer commands, const graphics::VulkanDevice& device) {
    if (stamps_ == VK_NULL_HANDLE && device_ == nullptr) {
        device_ = &device;
        stamps_ = gpu_timing::MakeStamps(device, commands, kStamps);
    }
    return stamps_ != VK_NULL_HANDLE;
}

void PassTrace::Start(VkCommandBuffer commands, const graphics::VulkanDevice& device) {
    if (!Stamps(commands, device) || used_ + 2 > kStamps) return;
    gpu_timing::Stamp(commands, stamps_, used_);
    started_ = used_++;
}

void PassTrace::Step(VkCommandBuffer commands, const graphics::VulkanDevice& device, const char* name) {
    if (step_) {
        gpu_timing::Stamp(commands, stamps_, used_);
        times_.push_back({.line = lines_.size(), .start = step_->start, .end = used_++, .step = true});
        lines_.push_back(std::format("frame {} step {}", frame_, step_->name));
        step_.reset();
    }
    // Two stamps are kept back for the pass around the step.
    if (name == nullptr || !Stamps(commands, device) || used_ + 4 > kStamps) return;
    gpu_timing::Stamp(commands, stamps_, used_);
    step_ = OpenStep{name, used_++};
}

void PassTrace::Stop(VkCommandBuffer commands) {
    if (!started_) return;
    gpu_timing::Stamp(commands, stamps_, used_);
    stopped_ = TracedTime{.start = *std::exchange(started_, std::nullopt), .end = used_++};
}

std::unique_ptr<TimedTrace> PassTrace::Flush(std::uint64_t buffer) {
    if (stamps_ != VK_NULL_HANDLE) {
        auto timed = std::make_unique<TimedTrace>(*device_, std::exchange(stamps_, VK_NULL_HANDLE), used_, buffer,
                                                  std::move(lines_), std::move(times_));
        lines_.clear();
        times_.clear();
        used_ = 0;
        return timed;
    }
    PrintLines(buffer, lines_);
    lines_.clear();
    return nullptr;
}

TimedTrace::TimedTrace(const graphics::VulkanDevice& device, VkQueryPool pool, std::uint32_t stamps,
                       std::uint64_t buffer, std::vector<std::string> lines, std::vector<TracedTime> times)
    : device_(device),
      pool_(pool),
      stamps_(stamps),
      buffer_(buffer),
      lines_(std::move(lines)),
      times_(std::move(times)) {}

TimedTrace::~TimedTrace() {
    if (pool_ != VK_NULL_HANDLE) vkDestroyQueryPool(device_.device(), pool_, nullptr);
}

void TimedTrace::Print() {
    // Pairs of value and availability.
    std::vector<std::uint64_t> results(std::size_t{stamps_} * 2);
    if (pool_ != VK_NULL_HANDLE && stamps_ != 0) {
        vkGetQueryPoolResults(device_.device(), pool_, 0, stamps_, results.size() * sizeof(std::uint64_t),
                              results.data(), 2 * sizeof(std::uint64_t),
                              VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    }
    double total = 0.0;
    for (const TracedTime& time : times_) {
        const std::size_t from = std::size_t{time.start} * 2;
        const std::size_t to = std::size_t{time.end} * 2;
        if (results[from + 1] == 0 || results[to + 1] == 0) continue;
        const double ms = gpu_timing::Milliseconds(device_, results[from], results[to]);
        if (!time.step) total += ms;
        lines_[time.line] += std::format(" gpu {:.3f} ms", ms);
    }
    PrintLines(buffer_, lines_);
    if (!times_.empty()) {
        std::fprintf(stderr, "  [metal] trace buffer %llu gpu %.3f ms in %zu timed items\n",
                     static_cast<unsigned long long>(buffer_), total, times_.size());
    }
}

}
