// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

// MTLCommandQueue, MTLCommandBuffer, its encoders and MTLRenderPassDescriptor.

#include <time.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

#include "appkit/ak.h"
#include "libsystem/clock.h"
#include "metal.h"
#include "metal_layer.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/graphics/pacing.h"
#include "nightcap/metal/command.h"

namespace nightcap::darwin::mtl {
namespace {

using namespace fnd;
using metal::Attachment;
using metal::CommandBuffer;
using metal::CommandQueue;
using metal::LoadAction;
using metal::RenderPass;
using metal::StoreAction;

Class g_queue_class, g_buffer_class, g_render_class, g_blit_class, g_attachment_class, g_attachments_class;

struct QueueState {
  Retained device;
  std::shared_ptr<CommandQueue> queue;
};
struct BufferState {
  Retained device;
  Retained queue;
  std::unique_ptr<CommandBuffer> commands;
  std::vector<void*> scheduled;
  // The windows of the drawables to show, told once the commit presented them.
  std::vector<int> windows;
  bool committed = false;

  ~BufferState() {
    for (void* block : scheduled) block_release(block);
  }
};
void report(const char* what, const Result<void>& result) { report_failure(what, result); }

Id queue_command_buffer(Id self, Sel) {
  const QueueState& queue = *state<QueueState>(self);
  auto commands = queue.queue->MakeCommandBuffer();
  if (!commands) {
    std::fprintf(stderr, "  [metal] commandBuffer: %s\n", commands.error().message.c_str());
    return nullptr;
  }
  auto* held = new BufferState{{objc::retain(queue.device.object)}, {objc::retain(self)}, std::move(*commands), {}, {}};
  return keep(make(g_buffer_class, held));
}

std::uint32_t index32(double value) { return value > 0 ? static_cast<std::uint32_t>(value) : 0; }

Attachment read_attachment(Id descriptor) {
  Attachment out;
  if (descriptor == nullptr) return out;
  out.texture = texture_of(ak::object_prop(descriptor, "texture"));
  out.resolve_texture = texture_of(ak::object_prop(descriptor, "resolveTexture"));
  out.level = index32(ak::number_prop(descriptor, "level"));
  out.slice = index32(ak::number_prop(descriptor, "slice"));
  out.load = static_cast<LoadAction>(index32(ak::number_prop(descriptor, "loadAction")));
  out.store = static_cast<StoreAction>(index32(ak::number_prop(descriptor, "storeAction")));
  const ak::Slot& colour = ak::slot(descriptor, "clearColor");
  for (std::size_t i = 0; i < 4; ++i) out.clear[i] = colour.v[i];
  out.clear_stencil = index32(ak::number_prop(descriptor, "clearStencil"));
  return out;
}

constexpr std::array<const char*, metal::kMaxColorAttachments> kSlotKeys{"0", "1", "2", "3", "4", "5", "6", "7"};

Id buffer_render_encoder(Id self, Sel, Id descriptor) {
  if (descriptor == nullptr) return nullptr;
  RenderPass pass;
  Id colors = ak::object_prop(descriptor, "colorAttachments");
  if (colors != nullptr) {
    for (std::size_t i = 0; i < pass.colors.size(); ++i) pass.colors[i] = read_attachment(ak::object_prop(colors, kSlotKeys[i]));
  }
  Id depth = ak::object_prop(descriptor, "depthAttachment");
  pass.depth = read_attachment(depth);
  if (depth != nullptr) pass.depth.clear[0] = ak::number_prop(depth, "clearDepth");
  pass.stencil = read_attachment(ak::object_prop(descriptor, "stencilAttachment"));
  if (const Result<void> begun = commands_of(self).BeginRenderPass(pass); !begun) {
    report("renderCommandEncoderWithDescriptor", begun);
    return nullptr;
  }
  return keep(make(g_render_class, new EncoderState{{objc::retain(self)}, nullptr}));
}
void render_end(Id self, Sel) { encoder_commands(self).EndRenderPass(); }

Id buffer_blit_encoder(Id self, Sel) { return keep(make(g_blit_class, new EncoderState{{objc::retain(self)}, nullptr})); }
void blit_end(Id, Sel) {}

void blit_texture_to_buffer(Id self, Sel, Id texture, std::uint64_t slice, std::uint64_t level, Triple origin,
                            Triple size, Id buffer, std::uint64_t offset, std::uint64_t bytes_per_row, std::uint64_t) {
  const auto source = texture_of(texture);
  const auto target = buffer_of(buffer);
  if (source == nullptr || target == nullptr) return;
  report("copyFromTexture:toBuffer:", encoder_commands(self).CopyTextureToBuffer(
                                          source, region_of(slice, level, origin, size), target, offset, clamp32(bytes_per_row)));
}
void blit_buffer_to_texture(Id self, Sel, Id buffer, std::uint64_t offset, std::uint64_t bytes_per_row, std::uint64_t,
                            Triple size, Id texture, std::uint64_t slice, std::uint64_t level, Triple origin) {
  const auto source = buffer_of(buffer);
  const auto target = texture_of(texture);
  if (source == nullptr || target == nullptr) return;
  const auto* contents = static_cast<const std::uint8_t*>(source->contents());
  const bool readable = contents != nullptr && offset < source->length();
  std::shared_ptr<metal::Buffer> staged;
  metal::TextureRegion staged_region;
  switch (override_upload(texture, level, origin, size, readable ? contents + offset : nullptr,
                          readable ? source->length() - offset : 0, bytes_per_row, &staged, &staged_region)) {
    case OverrideUpload::kStaged:
      report("copyFromBuffer:toTexture:",
             encoder_commands(self).CopyBufferToTexture(std::move(staged), 0, 0, texture_of(texture), staged_region));
      return;
    case OverrideUpload::kDropped:
      return;
    case OverrideUpload::kAsIs:
      break;
  }
  report("copyFromBuffer:toTexture:", encoder_commands(self).CopyBufferToTexture(
                                          source, offset, clamp32(bytes_per_row), target, region_of(slice, level, origin, size)));
}

void blit_buffer_to_buffer(Id self, Sel, Id source, std::uint64_t source_offset, Id target,
                           std::uint64_t target_offset, std::uint64_t size) {
  const auto from = buffer_of(source);
  const auto to = buffer_of(target);
  if (from == nullptr || to == nullptr) return;
  report("copyFromBuffer:toBuffer:",
         encoder_commands(self).CopyBufferToBuffer(from, source_offset, to, target_offset, size));
}

void note_present_kind(Sel sel) {
  static std::mutex lock;
  static std::vector<Sel> seen;
  const std::lock_guard guard(lock);
  if (std::find(seen.begin(), seen.end(), sel) != seen.end()) return;
  seen.push_back(sel);
  std::fprintf(stderr, "  [metal] the client presents with %s\n", sel);
}

void buffer_present(Id self, Sel sel, Id drawable) {
  if (sel != nullptr) note_present_kind(sel);
  const std::shared_ptr<metal::Layer::Drawable> shown = drawable_of(drawable);
  if (shown == nullptr) return;
  BufferState& held = *state<BufferState>(self);
  if (held.committed) return;
  held.commands->PresentDrawable(shown);
  held.windows.push_back(drawable_window(drawable));
}
void buffer_present_at(Id self, Sel sel, Id drawable, double media_time) {
  note_present_kind(sel);
  if (const std::shared_ptr<metal::Layer::Drawable> shown = drawable_of(drawable)) {
    timespec media{};
    clock_gettime(kUptimeClock, &media);
    const double ahead = media_time - (static_cast<double>(media.tv_sec) + static_cast<double>(media.tv_nsec) * 1e-9);
    shown->present_at_ns = ahead > 0 ? graphics::pacing::Now() + static_cast<std::uint64_t>(ahead * 1e9) : 0;
  }
  buffer_present(self, nullptr, drawable);
}
void buffer_present_after(Id self, Sel sel, Id drawable, double seconds) {
  note_present_kind(sel);
  if (const std::shared_ptr<metal::Layer::Drawable> shown = drawable_of(drawable)) {
    shown->min_interval_ns = seconds > 0 ? static_cast<std::uint64_t>(seconds * 1e9) : 0;
  }
  buffer_present(self, nullptr, drawable);
}

void buffer_add_scheduled(Id self, Sel, const void* block) {
  BufferState& held = *state<BufferState>(self);
  if (block != nullptr && !held.committed) held.scheduled.push_back(block_copy(block));
}

void buffer_add_completed(Id self, Sel, const void* block) {
  BufferState& held = *state<BufferState>(self);
  if (block == nullptr || held.committed) return;
  // Released with the handler, whether or not it ever runs.
  const std::shared_ptr<void> copy(block_copy(block), [](void* b) { block_release(b); });
  held.commands->OnCompleted([copy, self] {
    attach_thread();
    call_block<void>(copy.get(), self);
  });
}

void buffer_commit(Id self, Sel) {
  BufferState& held = *state<BufferState>(self);
  if (held.committed) return;
  held.committed = true;
  // The buffer outlives its last release until its handlers have run.
  objc::retain(self);
  held.commands->OnCompleted([self] {
    attach_thread();
    objc::release(self);
  });
  report("commit", held.commands->Commit());
  for (const int window : held.windows) appkit_backend().presented(window);
  for (void* block : held.scheduled) call_block<void>(block, self);
}

void buffer_wait_completed(Id self, Sel) { commands_of(self).WaitUntilCompleted(); }
// Commit submits before it returns, so a committed buffer is scheduled.
void buffer_wait_scheduled(Id, Sel) {}
void buffer_enqueue(Id, Sel) {}
std::uint64_t buffer_status(Id self, Sel) { return static_cast<std::uint64_t>(commands_of(self).status()); }
Id buffer_error(Id, Sel) { return nullptr; }
Id buffer_queue(Id self, Sel) { return state<BufferState>(self)->queue.object; }

constexpr std::uint64_t kLoadClear = 2, kStoreStore = 1;

Id pass_init(Id self, Sel) {
  Id colors = cmsg(g_attachments_class, "new");
  ak::set_object_prop(self, "colorAttachments", colors);
  objc::release(colors);
  // Depth and stencil clear by default and are not kept; colour is kept.
  for (const char* key : {"depthAttachment", "stencilAttachment"}) {
    Id attachment = cmsg(g_attachment_class, "new");
    ak::set_number_prop(attachment, "loadAction", static_cast<double>(kLoadClear));
    ak::set_number_prop(attachment, "clearDepth", 1.0);
    ak::set_object_prop(self, key, attachment);
    objc::release(attachment);
  }
  return self;
}
Id pass_make(Id cls, Sel) { return keep(msg(msg(cls, "alloc"), "init")); }

Id attachment_at(Id attachments, std::uint64_t index) {
  if (attachments == nullptr || index >= metal::kMaxColorAttachments) return nullptr;
  const char* key = kSlotKeys[index];
  Id attachment = ak::object_prop(attachments, key);
  if (attachment == nullptr) {
    attachment = cmsg(g_attachment_class, "new");
    ak::set_number_prop(attachment, "storeAction", static_cast<double>(kStoreStore));
    ak::slot(attachment, "clearColor").v[3] = 1.0;
    ak::set_object_prop(attachments, key, attachment);
    objc::release(attachment);
  }
  return attachment;
}
Id attachments_get(Id self, Sel, std::uint64_t index) { return attachment_at(self, index); }
void attachments_set(Id self, Sel, Id attachment, std::uint64_t index) {
  if (index < metal::kMaxColorAttachments) ak::set_object_prop(self, kSlotKeys[index], attachment);
}

}  // namespace

CommandBuffer& commands_of(Id buffer) { return *state<BufferState>(buffer)->commands; }

Id new_command_queue(Id device) {
  auto queue = CommandQueue::Create(device_of(device));
  if (!queue) {
    std::fprintf(stderr, "  [metal] newCommandQueue: %s\n", queue.error().message.c_str());
    return nullptr;
  }
  return make(g_queue_class, new QueueState{{objc::retain(device)}, std::move(*queue)});
}

void define_command_classes() {
  Builder queue = object_class("NightcapMTLCommandQueue", &dealloc<QueueState>);
  queue.method("device", device_getter<QueueState>)
      .method("commandBuffer", queue_command_buffer)
      .method("commandBufferWithUnretainedReferences", queue_command_buffer);
  g_queue_class = queue.finish();

  Builder buffer = object_class("NightcapMTLCommandBuffer", &dealloc<BufferState>);
  buffer.method("device", device_getter<BufferState>)
      .method("commandQueue", buffer_queue)
      .method("renderCommandEncoderWithDescriptor:", buffer_render_encoder)
      .method("blitCommandEncoder", buffer_blit_encoder)
      .method("presentDrawable:", buffer_present)
      .method("presentDrawable:atTime:", buffer_present_at)
      .method("presentDrawable:afterMinimumDuration:", buffer_present_after)
      .method("addScheduledHandler:", buffer_add_scheduled)
      .method("addCompletedHandler:", buffer_add_completed)
      .method("enqueue", buffer_enqueue)
      .method("commit", buffer_commit)
      .method("waitUntilScheduled", buffer_wait_scheduled)
      .method("waitUntilCompleted", buffer_wait_completed)
      .method("status", buffer_status)
      .method("error", buffer_error);
  add_compute_methods(buffer);
  g_buffer_class = buffer.finish();
  define_encoder_classes();

  Builder render = object_class("NightcapMTLRenderCommandEncoder", &dealloc<EncoderState>);
  render.method("endEncoding", render_end);
  add_render_methods(render);
  g_render_class = render.finish();

  Builder blit = object_class("NightcapMTLBlitCommandEncoder", &dealloc<EncoderState>);
  blit.method("endEncoding", blit_end)
      .method("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:"
              "destinationBytesPerRow:destinationBytesPerImage:",
              blit_texture_to_buffer)
      .method("copyFromBuffer:sourceOffset:sourceBytesPerRow:sourceBytesPerImage:sourceSize:toTexture:"
              "destinationSlice:destinationLevel:destinationOrigin:",
              blit_buffer_to_texture)
      .method("copyFromBuffer:sourceOffset:toBuffer:destinationOffset:size:", blit_buffer_to_buffer);
  add_blit_methods(blit);
  g_blit_class = blit.finish();

  Builder attachment = descriptor_class("MTLRenderPassAttachmentDescriptor");
  ak::define_props(attachment, {{"texture", '@'}, {"level", 'i'}, {"slice", 'i'}, {"depthPlane", 'i'},
                                {"resolveTexture", '@'}, {"resolveLevel", 'i'}, {"resolveSlice", 'i'},
                                {"resolveDepthPlane", 'i'}, {"loadAction", 'i'}, {"storeAction", 'i'},
                                {"clearColor", 'e'}, {"clearDepth", 'd'}, {"clearStencil", 'i'}});
  g_attachment_class = attachment.finish();

  Builder attachments = descriptor_class("MTLRenderPassColorAttachmentDescriptorArray");
  attachments.method("objectAtIndexedSubscript:", attachments_get)
      .method("setObject:atIndexedSubscript:", attachments_set);
  g_attachments_class = attachments.finish();

  Builder pass = descriptor_class("MTLRenderPassDescriptor");
  pass.method("init", pass_init).cmethod("renderPassDescriptor", pass_make);
  ak::define_props(pass, {{"colorAttachments", '@'}, {"depthAttachment", '@'}, {"stencilAttachment", '@'},
                          {"renderTargetArrayLength", 'i'}, {"visibilityResultBuffer", '@'}});
  pass.finish();
}

}  // namespace nightcap::darwin::mtl
