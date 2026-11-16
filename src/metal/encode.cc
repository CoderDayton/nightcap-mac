// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

// The command buffer's draws, dispatches and mipmap generation.

#include <algorithm>
#include <utility>

#include "command_state.h"

namespace nightcap::metal {
namespace {

using graphics::VulkanFail;

constexpr std::uint32_t kAllSets = 7;

std::uint32_t SetBit(air::SlotKind kind) { return kDirtySets << static_cast<std::uint32_t>(kind); }

// Orders what was written before against what reads it next. Vulkan runs a
// command buffer's commands in order only where it is told they depend.
void Barrier(VkCommandBuffer commands, VkPipelineStageFlags2 from, VkPipelineStageFlags2 to) {
  VkMemoryBarrier2 barrier{};
  barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
  barrier.srcStageMask = from;
  barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
  barrier.dstStageMask = to;
  barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
  VkDependencyInfo dependency{};
  dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  dependency.memoryBarrierCount = 1;
  dependency.pMemoryBarriers = &barrier;
  vkCmdPipelineBarrier2(commands, &dependency);
}

VkStencilOpState StencilOps(const std::optional<StencilFace>& face) {
  VkStencilOpState ops{};
  ops.compareOp = VK_COMPARE_OP_ALWAYS;
  if (!face) return ops;
  // MTLStencilOperation and MTLCompareFunction count as Vulkan's do.
  const auto op = [](std::uint64_t value) {
    return static_cast<VkStencilOp>(std::min<std::uint64_t>(value, VK_STENCIL_OP_DECREMENT_AND_WRAP));
  };
  ops.failOp = op(face->stencil_fail);
  ops.depthFailOp = op(face->depth_fail);
  ops.passOp = op(face->pass);
  ops.compareOp = static_cast<VkCompareOp>(std::min<std::uint64_t>(face->compare, VK_COMPARE_OP_ALWAYS));
  ops.compareMask = face->read_mask;
  ops.writeMask = face->write_mask;
  return ops;
}

void SetDepthStencilState(VkCommandBuffer commands, const DepthStencil& state, const PassState& pass) {
  const bool depth = pass.has_depth && (state.depth_write || state.depth_compare != VK_COMPARE_OP_ALWAYS);
  vkCmdSetDepthTestEnable(commands, depth ? VK_TRUE : VK_FALSE);
  vkCmdSetDepthWriteEnable(commands, state.depth_write ? VK_TRUE : VK_FALSE);
  vkCmdSetDepthCompareOp(commands,
                         static_cast<VkCompareOp>(std::min<std::uint64_t>(state.depth_compare, VK_COMPARE_OP_ALWAYS)));
  const bool stencil = pass.has_stencil && (state.front || state.back);
  vkCmdSetStencilTestEnable(commands, stencil ? VK_TRUE : VK_FALSE);
  const std::pair<VkStencilFaceFlags, VkStencilOpState> faces[] = {
      {VK_STENCIL_FACE_FRONT_BIT, StencilOps(state.front)}, {VK_STENCIL_FACE_BACK_BIT, StencilOps(state.back)}};
  for (const auto& [face, ops] : faces) {
    vkCmdSetStencilOp(commands, face, ops.failOp, ops.passOp, ops.depthFailOp, ops.compareOp);
    vkCmdSetStencilCompareMask(commands, face, ops.compareMask);
    vkCmdSetStencilWriteMask(commands, face, ops.writeMask);
  }
}

VkPrimitiveTopology Topology(Primitive primitive) {
  switch (primitive) {
    case Primitive::kPoint: return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    case Primitive::kLine: return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    case Primitive::kLineStrip: return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
    case Primitive::kTriangle: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    case Primitive::kTriangleStrip: break;
  }
  return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
}

Result<VkCommandBuffer> BeginDraws(const Device& device, Recording& recording, const PassState& pass) {
  const VkDevice vk = device.vulkan().device();
  if (recording.secondaries_used == recording.secondaries.size()) {
    VkCommandBufferAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate.commandPool = recording.pool;
    allocate.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
    allocate.commandBufferCount = 1;
    VkCommandBuffer made = VK_NULL_HANDLE;
    if (const VkResult result = vkAllocateCommandBuffers(vk, &allocate, &made); result != VK_SUCCESS) {
      return VulkanFail("vkAllocateCommandBuffers", result);
    }
    recording.secondaries.push_back(made);
  }
  const VkCommandBuffer draws = recording.secondaries[recording.secondaries_used];
  VkCommandBufferInheritanceRenderingInfo rendering{};
  rendering.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO;
  rendering.colorAttachmentCount = pass.color_count;
  rendering.pColorAttachmentFormats = pass.formats.data();
  rendering.depthAttachmentFormat = pass.depth_format;
  rendering.stencilAttachmentFormat = pass.stencil_format;
  rendering.rasterizationSamples = pass.samples;
  VkCommandBufferInheritanceInfo inheritance{};
  inheritance.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO;
  inheritance.pNext = &rendering;
  VkCommandBufferBeginInfo begin{};
  begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT | VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
  begin.pInheritanceInfo = &inheritance;
  if (const VkResult result = vkBeginCommandBuffer(draws, &begin); result != VK_SUCCESS) {
    return VulkanFail("vkBeginCommandBuffer", result);
  }
  ++recording.secondaries_used;
  const float no_blend_colour[4] = {};
  vkCmdSetBlendConstants(draws, no_blend_colour);
  return draws;
}

}  // namespace

void CommandBuffer::SetBuffer(air::Stage stage, std::uint64_t slot, std::shared_ptr<Buffer> buffer,
                              std::uint64_t offset) {
  if (slot >= kBufferSlots) return;
  StageBindings::BufferBinding& binding = state_->bindings[static_cast<std::size_t>(stage)].buffers[slot];
  if (binding.buffer != buffer) state_->render.dirty |= SetBit(air::SlotKind::kBuffer);
  binding = {std::move(buffer), offset};
  state_->render.dirty |= kDirtyOffsets | kDirtyVertexBuffers;
}

void CommandBuffer::SetBufferOffset(air::Stage stage, std::uint64_t slot, std::uint64_t offset) {
  if (slot >= kBufferSlots) return;
  state_->bindings[static_cast<std::size_t>(stage)].buffers[slot].offset = offset;
  state_->render.dirty |= kDirtyOffsets | kDirtyVertexBuffers;
}

void CommandBuffer::SetTexture(air::Stage stage, std::uint64_t slot, std::shared_ptr<Texture> texture) {
  if (slot >= kTextureSlots) return;
  std::shared_ptr<Texture>& bound = state_->bindings[static_cast<std::size_t>(stage)].textures[slot];
  if (bound == texture) return;
  bound = std::move(texture);
  state_->render.dirty |= SetBit(air::SlotKind::kTexture);
}

void CommandBuffer::SetSampler(air::Stage stage, std::uint64_t slot, std::shared_ptr<Sampler> sampler) {
  if (slot >= kSamplerSlots) return;
  std::shared_ptr<Sampler>& bound = state_->bindings[static_cast<std::size_t>(stage)].samplers[slot];
  if (bound == sampler) return;
  bound = std::move(sampler);
  state_->render.dirty |= SetBit(air::SlotKind::kSampler);
}

void CommandBuffer::ResetKernelBindings() { state_->bindings[static_cast<std::size_t>(air::Stage::kKernel)] = {}; }

void CommandBuffer::SetRenderPipeline(std::shared_ptr<RenderPipeline> pipeline) {
  RenderState& render = state_->render;
  if (render.pipeline == pipeline) return;
  render.pipeline = std::move(pipeline);
  render.made = VK_NULL_HANDLE;
  // Another pipeline has another layout, which unbinds what the last bound.
  render.dirty |= kAllSets * kDirtySets | kDirtyOffsets | kDirtyVertexBuffers;
}

void CommandBuffer::SetDepthStencil(std::shared_ptr<const DepthStencil> state) {
  state_->render.depth_stencil = std::move(state);
  state_->render.dirty |= kDirtyDepthStencil;
}

void CommandBuffer::SetViewport(const Viewport& viewport) {
  state_->render.viewport = viewport;
  state_->render.dirty |= kDirtyViewport;
}

void CommandBuffer::SetScissor(std::uint64_t x, std::uint64_t y, std::uint64_t width, std::uint64_t height) {
  // Metal refuses a rectangle outside the render target; Vulkan must not
  // be given one.
  const VkExtent2D area = state_->pass.area;
  const auto left = static_cast<std::uint32_t>(std::min<std::uint64_t>(x, area.width));
  const auto top = static_cast<std::uint32_t>(std::min<std::uint64_t>(y, area.height));
  state_->render.scissor = {{static_cast<std::int32_t>(left), static_cast<std::int32_t>(top)},
                            {static_cast<std::uint32_t>(std::min<std::uint64_t>(width, area.width - left)),
                             static_cast<std::uint32_t>(std::min<std::uint64_t>(height, area.height - top))}};
  state_->render.dirty |= kDirtyScissor;
}

void CommandBuffer::SetCullMode(std::uint64_t mode) {
  state_->render.cull = mode;
  state_->render.dirty |= kDirtyRaster;
}

void CommandBuffer::SetFrontFacing(std::uint64_t winding) {
  state_->render.winding = winding;
  state_->render.dirty |= kDirtyRaster;
}

void CommandBuffer::SetDepthBias(float bias, float slope_scale, float clamp) {
  RenderState& render = state_->render;
  render.depth_bias = bias;
  render.slope_scale = slope_scale;
  render.bias_clamp = clamp;
  render.dirty |= kDirtyRaster;
}

void CommandBuffer::SetDepthClamp(bool clamp) { state_->render.depth_clamp = clamp; }
void CommandBuffer::SetWireframe(bool wireframe) { state_->render.wireframe = wireframe; }

void CommandBuffer::SetStencilReference(std::uint32_t reference) {
  state_->render.stencil_reference = reference;
  state_->render.dirty |= kDirtyStencilReference;
}

std::atomic<std::uint64_t>& DrawCounter() {
  static std::atomic<std::uint64_t> draws{0};
  return draws;
}

Result<VkCommandBuffer> CommandBuffer::PrepareDraw(Primitive primitive) {
  DrawCounter().fetch_add(1, std::memory_order_relaxed);
  State& state = *state_;
  RenderState& render = state.render;
  PassState& pass = state.pass;
  if (state.committed || !state.in_pass) return fail("a draw needs a render pass");
  if (render.pipeline == nullptr) return fail("a draw needs a render pipeline");
  if (primitive > Primitive::kTriangleStrip) return fail("a draw names a primitive Metal does not have");
  const RenderVariant variant{primitive, render.wireframe, render.depth_clamp};
  const RenderVariant& last = render.made_variant;
  if (render.made == VK_NULL_HANDLE || last.primitive != variant.primitive || last.wireframe != variant.wireframe ||
      last.depth_clamp != variant.depth_clamp) {
    NIGHTCAP_TRY(made, render.pipeline->Get(variant));
    render.made = made;
    render.made_variant = variant;
  }
  const VkPipeline pipeline = render.made;
  if (pass.draws == VK_NULL_HANDLE) {
    NIGHTCAP_TRY(draws, BeginDraws(*state.device, state.submission.recording, pass));
    pass.draws = draws;
  }
  const VkCommandBuffer commands = pass.draws;
  const ShaderLayout& layout = render.pipeline->layout();

  const StageBindings& vertex = state.bindings[static_cast<std::size_t>(air::Stage::kVertex)];
  if ((render.dirty & kDirtyVertexBuffers) != 0) {
    for (std::uint32_t slot = 0; slot < kBufferSlots; ++slot) {
      if ((render.pipeline->vertex_buffers() & (1U << slot)) != 0 && vertex.buffers[slot].buffer == nullptr) {
        return fail("the pipeline's vertices are in buffer " + std::to_string(slot) + ", which has nothing bound");
      }
    }
  }
  const ShaderResources resources{state.device->vulkan().device(), commands, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                  &layout,  &state.bindings, &state.submission.recording.arena,
                                  &state.submission.keep, &pass.reads};
  NIGHTCAP_TRY_VOID(BindSets(resources, (render.dirty / kDirtySets) & kAllSets));
  if ((render.dirty & kDirtyOffsets) != 0) NIGHTCAP_TRY_VOID(PushBufferOffsets(resources));

  if (pipeline != render.bound) {
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    if (render.bound == VK_NULL_HANDLE) state.submission.keep.push_back(render.pipeline);
    render.bound = pipeline;
  }
  if (render.topology != primitive) {
    vkCmdSetPrimitiveTopology(commands, Topology(primitive));
    // Metal's strips restart at the highest index, always.
    const bool strip = primitive == Primitive::kLineStrip || primitive == Primitive::kTriangleStrip;
    vkCmdSetPrimitiveRestartEnable(commands, strip ? VK_TRUE : VK_FALSE);
    render.topology = primitive;
  }
  if ((render.dirty & kDirtyViewport) != 0) {
    // Upside down: the shaders keep Metal's clip space, whose y points up.
    const Viewport& v = render.viewport;
    const VkViewport viewport{static_cast<float>(v.x),     static_cast<float>(v.y + v.height),
                              static_cast<float>(v.width), -static_cast<float>(v.height),
                              static_cast<float>(v.near),  static_cast<float>(v.far)};
    vkCmdSetViewport(commands, 0, 1, &viewport);
  }
  if ((render.dirty & kDirtyScissor) != 0) vkCmdSetScissor(commands, 0, 1, &render.scissor);
  if ((render.dirty & kDirtyRaster) != 0) {
    // MTLCullMode counts as Vulkan's does; MTLWinding has clockwise first.
    vkCmdSetCullMode(commands, static_cast<VkCullModeFlags>(std::min<std::uint64_t>(render.cull, 2)));
    vkCmdSetFrontFace(commands, render.winding == 0 ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE);
    const bool biased = render.depth_bias != 0.0F || render.slope_scale != 0.0F;
    const bool clamps = state.device->vulkan().features().depthBiasClamp == VK_TRUE;
    vkCmdSetDepthBiasEnable(commands, biased ? VK_TRUE : VK_FALSE);
    vkCmdSetDepthBias(commands, render.depth_bias, clamps ? render.bias_clamp : 0.0F, render.slope_scale);
  }
  if ((render.dirty & kDirtyDepthStencil) != 0) {
    SetDepthStencilState(commands, render.depth_stencil != nullptr ? *render.depth_stencil : DepthStencil{}, pass);
  }
  if ((render.dirty & kDirtyStencilReference) != 0) {
    vkCmdSetStencilReference(commands, VK_STENCIL_FACE_FRONT_AND_BACK, render.stencil_reference);
  }
  if ((render.dirty & kDirtyVertexBuffers) != 0) {
    for (std::uint32_t slot = 0; slot < kBufferSlots; ++slot) {
      if ((render.pipeline->vertex_buffers() & (1U << slot)) == 0) continue;
      const StageBindings::BufferBinding& binding = vertex.buffers[slot];
      const VkBuffer handle = binding.buffer->handle();
      vkCmdBindVertexBuffers(commands, slot, 1, &handle, &binding.offset);
      state.submission.keep.push_back(binding.buffer);
    }
  }
  render.dirty = 0;
  return commands;
}

Result<void> CommandBuffer::Draw(Primitive primitive, std::uint32_t first, std::uint32_t count,
                                 std::uint32_t instances, std::uint32_t base_instance) {
  if (count == 0 || instances == 0) return {};
  NIGHTCAP_TRY(commands, PrepareDraw(primitive));
  vkCmdDraw(commands, count, instances, first, base_instance);
  return {};
}

Result<void> CommandBuffer::DrawIndexed(Primitive primitive, std::uint32_t count, bool wide,
                                        std::shared_ptr<Buffer> indices, std::uint64_t offset,
                                        std::uint32_t instances, std::int32_t base_vertex,
                                        std::uint32_t base_instance) {
  if (count == 0 || instances == 0) return {};
  const std::uint64_t bytes = std::uint64_t{count} * (wide ? 4 : 2);
  if (indices == nullptr || offset > indices->length() || bytes > indices->length() - offset) {
    return fail("a draw's indices are outside its index buffer");
  }
  NIGHTCAP_TRY(commands, PrepareDraw(primitive));
  vkCmdBindIndexBuffer(commands, indices->handle(), offset, wide ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
  vkCmdDrawIndexed(commands, count, instances, 0, base_vertex, base_instance);
  state_->submission.keep.push_back(std::move(indices));
  return {};
}

Result<void> CommandBuffer::Dispatch(std::shared_ptr<ComputePipeline> pipeline,
                                     const std::array<std::uint32_t, 3>& groups,
                                     const std::array<std::uint32_t, 3>& threads_per_group) {
  State& state = *state_;
  if (state.committed || state.in_pass) return fail("the command buffer cannot dispatch now");
  if (pipeline == nullptr) return fail("a dispatch needs a compute pipeline");
  const auto zero = [](const std::array<std::uint32_t, 3>& size) { return size[0] == 0 || size[1] == 0 || size[2] == 0; };
  if (zero(threads_per_group)) return fail("a dispatch needs threads in its threadgroups");
  if (zero(groups)) return {};
  NIGHTCAP_TRY(made, pipeline->Get(threads_per_group));
  const State::Held held = state.HoldDrawables();
  if (!held.live) return fail(kDrawableGone);

  const VkCommandBuffer commands = state.submission.recording.commands;
  std::vector<std::shared_ptr<Texture>> textures;
  const ShaderResources resources{state.device->vulkan().device(), commands, VK_PIPELINE_BIND_POINT_COMPUTE,
                                  &pipeline->layout(), &state.bindings, &state.submission.recording.arena,
                                  &state.submission.keep, &textures};
  NIGHTCAP_TRY_VOID(BindSets(resources, kAllSets));
  NIGHTCAP_TRY_VOID(PushBufferOffsets(resources));
  for (std::shared_ptr<Texture>& texture : textures) {
    Transition(commands, *texture, ShaderImageLayout(*texture));
    state.touched.push_back(std::move(texture));
  }
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, made);
  vkCmdDispatch(commands, groups[0], groups[1], groups[2]);
  Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
  state.submission.keep.push_back(std::move(pipeline));
  return {};
}

Result<void> CommandBuffer::CopyTextureToTexture(std::shared_ptr<Texture> source, const TextureRegion& region,
                                                 std::shared_ptr<Texture> target, const TextureRegion& target_origin) {
  State& state = *state_;
  if (state.committed || state.in_pass) return fail("the command buffer cannot copy now");
  if (source == nullptr || target == nullptr || source == target) return fail("a copy needs two textures");
  TextureRegion landing = target_origin;
  landing.size = region.size;
  NIGHTCAP_TRY(from, RegionFits(*source, region));
  NIGHTCAP_TRY(to, RegionFits(*target, landing));
  if (source->format().block_bytes != target->format().block_bytes ||
      source->format().aspects != target->format().aspects ||
      source->descriptor().sample_count != target->descriptor().sample_count) {
    return fail("the copy's textures hold different kinds of texel");
  }
  if (source->layout() == VK_IMAGE_LAYOUT_UNDEFINED) return fail("the texture has no contents to copy");
  const State::Held held = state.HoldDrawables();
  if (!held.live) return fail(kDrawableGone);
  const VkCommandBuffer commands = state.submission.recording.commands;
  Transition(commands, *source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  Transition(commands, *target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkImageCopy copy{};
  copy.srcSubresource = {source->format().aspects, region.level, region.slice, 1};
  copy.srcOffset = region.origin;
  copy.dstSubresource = {target->format().aspects, landing.level, landing.slice, 1};
  copy.dstOffset = landing.origin;
  copy.extent = {std::min(from.width, to.width), std::min(from.height, to.height), region.size.depth};
  vkCmdCopyImage(commands, source->image(), source->layout(), target->image(), target->layout(), 1, &copy);
  state.touched.push_back(std::move(source));
  state.touched.push_back(std::move(target));
  return {};
}

Result<void> CommandBuffer::GenerateMipmaps(std::shared_ptr<Texture> texture) {
  State& state = *state_;
  if (state.committed || state.in_pass) return fail("the command buffer cannot make mipmaps now");
  if (texture == nullptr || texture->is_drawable()) return fail("mipmaps need a texture that is not a drawable's");
  const PixelFormat& format = texture->format();
  // Vulkan filters neither compressed blocks nor depth.
  if (format.block_width != 1 || format.aspects != VK_IMAGE_ASPECT_COLOR_BIT) {
    return fail("the texture's format cannot be filtered into mipmaps");
  }
  if (texture->layout() == VK_IMAGE_LAYOUT_UNDEFINED) return {};
  const State::Held held = state.HoldDrawables();
  if (!held.live) return fail(kDrawableGone);
  const VkCommandBuffer commands = state.submission.recording.commands;
  // Every level stays in one layout, which serves both ends of a copy.
  Transition(commands, *texture, VK_IMAGE_LAYOUT_GENERAL);
  const auto corner = [](VkExtent3D extent) {
    return VkOffset3D{static_cast<std::int32_t>(extent.width), static_cast<std::int32_t>(extent.height),
                      static_cast<std::int32_t>(extent.depth)};
  };
  for (std::uint32_t level = 1; level < texture->descriptor().mip_levels; ++level) {
    VkImageBlit blit{};
    blit.srcSubresource = {format.aspects, level - 1, 0, texture->layers()};
    blit.srcOffsets[1] = corner(texture->LevelExtent(level - 1));
    blit.dstSubresource = {format.aspects, level, 0, texture->layers()};
    blit.dstOffsets[1] = corner(texture->LevelExtent(level));
    vkCmdBlitImage(commands, texture->image(), VK_IMAGE_LAYOUT_GENERAL, texture->image(), VK_IMAGE_LAYOUT_GENERAL, 1,
                   &blit, VK_FILTER_LINEAR);
    Barrier(commands, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
  }
  state.touched.push_back(std::move(texture));
  return {};
}

}  // namespace nightcap::metal
