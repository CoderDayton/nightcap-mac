// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_SRC_METAL_COMMAND_STATE_H_
#define NIGHTCAP_SRC_METAL_COMMAND_STATE_H_

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <vector>

#include "bindings.h"
#include "nightcap/metal/command.h"

namespace nightcap::metal {

std::atomic<std::uint64_t>& DrawCounter();

// A pool of its own for each buffer: a VkCommandPool takes one thread at a
// time, and Metal lets each buffer be encoded on a different one.
struct Recording {
  VkCommandPool pool = VK_NULL_HANDLE;
  VkCommandBuffer commands = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  std::vector<VkCommandBuffer> secondaries;
  std::size_t secondaries_used = 0;
  DescriptorArena arena;
};

struct Completion {
  std::mutex lock;
  std::condition_variable changed;
  CommandStatus status = CommandStatus::kNotEnqueued;
  // After the handlers: they read the final status, and a waiter must not
  // return before they ran.
  bool finished = false;

  void Set(CommandStatus value) {
    const std::lock_guard guard(lock);
    status = value;
  }
  void Finish() {
    {
      const std::lock_guard guard(lock);
      finished = true;
    }
    changed.notify_all();
  }
};

struct Submission {
  Recording recording;
  std::shared_ptr<Completion> completion;
  std::vector<std::function<void()>> handlers;
  // What the commands use, alive until the GPU is done with it.
  std::vector<std::shared_ptr<const void>> keep;
  bool submitted = false;
};

// A render pass is begun in Vulkan only when Metal ends it. A texture a draw
// samples must be moved to its layout before the pass begins, and which
// those are is known only after the draws; so they are recorded apart.
struct PassState {
  std::array<VkRenderingAttachmentInfo, kMaxColorAttachments> colors{};
  VkRenderingAttachmentInfo depth{};
  VkRenderingAttachmentInfo stencil{};
  std::array<VkFormat, kMaxColorAttachments> formats{};
  VkFormat depth_format = VK_FORMAT_UNDEFINED;
  VkFormat stencil_format = VK_FORMAT_UNDEFINED;
  std::uint32_t color_count = 0;
  bool has_depth = false;
  bool has_stencil = false;
  VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
  VkExtent2D area{};
  std::vector<const Texture*> targets;
  // Null until something is drawn.
  VkCommandBuffer draws = VK_NULL_HANDLE;
  std::vector<std::shared_ptr<Texture>> reads;
};

inline constexpr std::uint32_t kDirtyViewport = 1;
inline constexpr std::uint32_t kDirtyScissor = 2;
inline constexpr std::uint32_t kDirtyRaster = 4;
inline constexpr std::uint32_t kDirtyDepthStencil = 8;
inline constexpr std::uint32_t kDirtyStencilReference = 16;
inline constexpr std::uint32_t kDirtyVertexBuffers = 32;
inline constexpr std::uint32_t kDirtyOffsets = 64;
// Shifted left by the air::SlotKind whose descriptor set is stale.
inline constexpr std::uint32_t kDirtySets = 128;
inline constexpr std::uint32_t kDirtyEverything = 0x3FF;

struct RenderState {
  std::shared_ptr<RenderPipeline> pipeline;
  std::shared_ptr<const DepthStencil> depth_stencil;
  Viewport viewport;
  VkRect2D scissor{};
  std::uint64_t cull = 0;
  std::uint64_t winding = 0;
  float depth_bias = 0.0F;
  float slope_scale = 0.0F;
  float bias_clamp = 0.0F;
  bool depth_clamp = false;
  bool wireframe = false;
  std::uint32_t stencil_reference = 0;
  VkPipeline bound = VK_NULL_HANDLE;
  VkPipeline made = VK_NULL_HANDLE;
  RenderVariant made_variant;
  std::optional<Primitive> topology;
  std::uint32_t dirty = kDirtyEverything;
};

inline constexpr const char* kDrawableGone = "a drawable the commands draw to has lost its image";

void Transition(VkCommandBuffer commands, Texture& texture, VkImageLayout layout);
// Fails for a drawable's texture, or a region that is not inside a level.
Result<VkExtent3D> RegionFits(const Texture& texture, const TextureRegion& region);

struct CommandBuffer::State {
  std::shared_ptr<CommandQueue::Shared> queue;
  std::shared_ptr<Device> device;
  Submission submission;
  std::shared_ptr<Completion> completion;
  std::vector<std::shared_ptr<Layer::Drawable>> presents;
  std::vector<std::shared_ptr<Texture>> touched;
  bool in_pass = false;
  bool committed = false;
  // A pass's draws could not be recorded: the commands cannot run.
  bool broken = false;
  PassState pass;
  RenderState render;
  Bindings bindings;

  struct Held {
    std::vector<std::unique_lock<std::recursive_mutex>> locks;
    // False once a drawable the commands drew to has lost its image.
    // Nothing more may be recorded then, and the commands cannot run.
    bool live = true;
  };
  // A resize or a closed window can take a drawable's image at any time,
  // so the owners of those drawn to, and of `more`, are held while the
  // caller records or submits: in one order for every thread.
  Held HoldDrawables(const std::vector<const Texture*>& more = {}) const {
    std::vector<const Texture*> owned;
    std::vector<ImageOwner*> owners;
    for (const auto& texture : touched) {
      if (texture->owner() == nullptr) continue;
      owned.push_back(texture.get());
      owners.push_back(texture->owner());
    }
    for (const Texture* texture : more) {
      if (texture->owner() != nullptr) owners.push_back(texture->owner());
    }
    std::sort(owners.begin(), owners.end());
    owners.erase(std::unique(owners.begin(), owners.end()), owners.end());
    Held held;
    for (ImageOwner* owner : owners) held.locks.push_back(owner->Hold());
    held.live = std::all_of(owned.begin(), owned.end(), [](const Texture* texture) { return texture->IsLive(); });
    return held;
  }
};

}

#endif
