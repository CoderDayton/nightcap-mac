// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_PASS_TRACE_H_
#define NIGHTCAP_SRC_METAL_PASS_TRACE_H_

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/graphics/vulkan_device.h"
#include "nightcap/metal/command.h"
#include "nightcap/metal/pipeline.h"

namespace nightcap::metal {

// NIGHTCAP_METAL_PASS_TRACE=1: one frame in every kPassTraceEvery has each
// render pass, dispatch and texture copy written to the session log.
inline constexpr std::uint64_t kPassTraceEvery = 600;

void CountTracedFrame();

struct TracedTime {
    std::size_t line = 0;
    std::uint32_t start = 0;
    std::uint32_t end = 0;
    // A step, already counted in the pass around it.
    bool step = false;
};

// A traced buffer whose lines carry GPU times, printed once its fence is done.
class TimedTrace {
public:
    TimedTrace(const graphics::VulkanDevice& device, VkQueryPool pool, std::uint32_t stamps, std::uint64_t buffer,
               std::vector<std::string> lines, std::vector<TracedTime> times);
    TimedTrace(const TimedTrace&) = delete;
    TimedTrace& operator=(const TimedTrace&) = delete;
    ~TimedTrace();
    void Print();

private:
    const graphics::VulkanDevice& device_;
    VkQueryPool pool_;
    std::uint32_t stamps_;
    std::uint64_t buffer_;
    std::vector<std::string> lines_;
    std::vector<TracedTime> times_;
};

class PassTrace {
public:
    PassTrace() = default;
    PassTrace(const PassTrace&) = delete;
    PassTrace& operator=(const PassTrace&) = delete;
    // A buffer dropped before its commit.
    ~PassTrace();
    // Decided once per command buffer, at its first pass.
    bool on() {
        if (!decided_) Decide();
        return on_;
    }
    void Begin(const RenderPass& pass);
    void Draw(const RenderPipeline* pipeline, const Viewport& viewport, const VkRect2D& scissor,
              const DepthStencil* depth_stencil);
    void End(const std::vector<std::shared_ptr<Texture>>& reads);
    void Note(std::string line);
    // Around a pass, dispatch or copy, outside a render pass: the line written
    // after Stop gets its GPU time.
    void Start(VkCommandBuffer commands, const graphics::VulkanDevice& device);
    void Stop(VkCommandBuffer commands);
    // Times our own work, such as the upscaler's, step by step: ends the step
    // before and starts `name`, or only ends it when null. Steps may sit inside
    // a timed pass, outside a render pass instance.
    void Step(VkCommandBuffer commands, const graphics::VulkanDevice& device, const char* name);
    // Prints the lines now, or hands them over to print after the fence when
    // they carry GPU times.
    std::unique_ptr<TimedTrace> Flush(std::uint64_t buffer);

private:
    void Decide();
    void Push(std::string line);
    // The pool, made at the first timed item; false when there is none.
    bool Stamps(VkCommandBuffer commands, const graphics::VulkanDevice& device);

    bool decided_ = false;
    bool on_ = false;
    std::uint64_t frame_ = 0;
    std::uint32_t passes_ = 0;
    std::string targets_;
    std::uint32_t draws_ = 0;
    std::vector<const RenderPipeline*> pipelines_;
    std::uint32_t more_pipelines_ = 0;
    std::optional<Viewport> viewport_;
    std::optional<VkRect2D> scissor_;
    std::optional<DepthStencil> depth_stencil_;
    std::vector<std::string> lines_;
    const graphics::VulkanDevice* device_ = nullptr;
    VkQueryPool stamps_ = VK_NULL_HANDLE;
    std::uint32_t used_ = 0;
    std::optional<std::uint32_t> started_;
    std::optional<TracedTime> stopped_;
    struct OpenStep {
        const char* name;
        std::uint32_t start;
    };
    std::optional<OpenStep> step_;
    std::vector<TracedTime> times_;
};

// "#1a2b 1280x720 fmt 115 x4" and so on: the number tells textures apart.
std::string DescribeTexture(const Texture* texture);
std::string DescribePipeline(const RenderPipeline& pipeline);

}

#endif
