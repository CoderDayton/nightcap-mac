// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_PASS_TRACE_H_
#define NIGHTCAP_SRC_METAL_PASS_TRACE_H_

#include <vulkan/vulkan.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/metal/command.h"
#include "nightcap/metal/pipeline.h"

namespace nightcap::metal {

// NIGHTCAP_METAL_PASS_TRACE=1: one frame in every kPassTraceEvery has each
// render pass, dispatch and texture copy written to the session log.
inline constexpr std::uint64_t kPassTraceEvery = 600;

void CountTracedFrame();

class PassTrace {
 public:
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
  void Flush(std::uint64_t buffer);

 private:
  void Decide();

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
};

// "#1a2b 1280x720 fmt 115 x4" and so on: the number tells textures apart.
std::string DescribeTexture(const Texture* texture);
std::string DescribePipeline(const RenderPipeline& pipeline);

}

#endif
