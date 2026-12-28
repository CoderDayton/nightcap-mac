// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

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

Class g_queue_class, g_buffer_class, g_render_class, g_blit_class, g_attachment_class, g_attachments_class,
    g_pass_class;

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
    auto* held =
        new BufferState{{objc::retain(queue.device.object)}, {objc::retain(self)}, std::move(*commands), {}, {}};
    return keep(make(g_buffer_class, held));
}

struct AttachmentState {
    Id texture = nullptr;
    Id resolve_texture = nullptr;
    std::uint64_t level = 0, slice = 0, depth_plane = 0;
    std::uint64_t resolve_level = 0, resolve_slice = 0, resolve_depth_plane = 0;
    std::uint64_t load = 0, store = 0, clear_stencil = 0;
    ak::Insets clear_color;
    double clear_depth = 0.0;
    ~AttachmentState() {
        objc::release(texture);
        objc::release(resolve_texture);
    }
};
struct AttachmentsState {
    std::array<Id, metal::kMaxColorAttachments> at{};
    ~AttachmentsState() {
        for (Id attachment : at) objc::release(attachment);
    }
};
struct PassState {
    Id colors = nullptr;
    Id depth = nullptr;
    Id stencil = nullptr;
    Id visibility = nullptr;
    std::uint64_t array_length = 0;
    ~PassState() {
        objc::release(colors);
        objc::release(depth);
        objc::release(stencil);
        objc::release(visibility);
    }
};

template <typename T>
T& fields(Id self) {
    void*& slot = fnd::state_slot(self);
    if (slot == nullptr) slot = new T;
    return *static_cast<T*>(slot);
}

Attachment read_attachment(Id descriptor) {
    Attachment out;
    if (!is_kind(descriptor, g_attachment_class)) return out;
    const AttachmentState& from = fields<AttachmentState>(descriptor);
    out.texture = texture_of(from.texture);
    out.resolve_texture = texture_of(from.resolve_texture);
    out.level = clamp32(from.level);
    out.slice = clamp32(from.slice);
    out.load = static_cast<LoadAction>(clamp32(from.load));
    out.store = static_cast<StoreAction>(clamp32(from.store));
    out.clear = {from.clear_color.top, from.clear_color.left, from.clear_color.bottom, from.clear_color.right};
    out.clear_stencil = clamp32(from.clear_stencil);
    return out;
}

Id buffer_render_encoder(Id self, Sel, Id descriptor) {
    if (!is_kind(descriptor, g_pass_class)) return nullptr;
    RenderPass pass;
    const PassState& from = fields<PassState>(descriptor);
    if (is_kind(from.colors, g_attachments_class)) {
        const AttachmentsState& colors = fields<AttachmentsState>(from.colors);
        for (std::size_t i = 0; i < pass.colors.size(); ++i) pass.colors[i] = read_attachment(colors.at[i]);
    }
    pass.depth = read_attachment(from.depth);
    if (is_kind(from.depth, g_attachment_class)) pass.depth.clear[0] = fields<AttachmentState>(from.depth).clear_depth;
    pass.stencil = read_attachment(from.stencil);
    if (const Result<void> begun = commands_of(self).BeginRenderPass(pass); !begun) {
        report("renderCommandEncoderWithDescriptor", begun);
        return nullptr;
    }
    return keep(make(g_render_class, new EncoderState{{objc::retain(self)}, nullptr, &commands_of(self)}));
}
void render_end(Id self, Sel) { encoder_commands(self).EndRenderPass(); }

Id buffer_blit_encoder(Id self, Sel) {
    return keep(make(g_blit_class, new EncoderState{{objc::retain(self)}, nullptr, &commands_of(self)}));
}
void blit_end(Id, Sel) {}

void blit_texture_to_buffer(Id self, Sel, Id texture, std::uint64_t slice, std::uint64_t level, Triple origin,
                            Triple size, Id buffer, std::uint64_t offset, std::uint64_t bytes_per_row, std::uint64_t) {
    const auto source = game_texture_of(texture);
    const auto target = buffer_of(buffer);
    if (source == nullptr || target == nullptr) return;
    report("copyFromTexture:toBuffer:",
           encoder_commands(self).CopyTextureToBuffer(source, region_of(slice, level, origin, size), target, offset,
                                                      clamp32(bytes_per_row)));
}
void blit_buffer_to_texture(Id self, Sel, Id buffer, std::uint64_t offset, std::uint64_t bytes_per_row, std::uint64_t,
                            Triple size, Id texture, std::uint64_t slice, std::uint64_t level, Triple origin) {
    const auto source = buffer_of(buffer);
    const auto target = game_texture_of(texture);
    if (source == nullptr || target == nullptr) return;
    CommandBuffer& commands = encoder_commands(self);
    const Result<void> copied = commands.CopyBufferToTexture(source, offset, clamp32(bytes_per_row), target,
                                                             region_of(slice, level, origin, size));
    report("copyFromBuffer:toTexture:", copied);
    if (copied) note_blit_upload(texture, slice, level, origin, size, source, offset, bytes_per_row, commands);
}

void blit_buffer_to_buffer(Id self, Sel, Id source, std::uint64_t source_offset, Id target, std::uint64_t target_offset,
                           std::uint64_t size) {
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
    BufferState& held = *state<BufferState>(self);
    if (held.committed) return;
    const std::shared_ptr<metal::Layer::Drawable> shown = drawable_of(drawable);
    if (shown == nullptr) {
        present_offscreen(drawable, *held.commands);
        return;
    }
    held.commands->PresentDrawable(shown);
    held.windows.push_back(drawable_window(drawable));
}
void buffer_present_at(Id self, Sel sel, Id drawable, double media_time) {
    note_present_kind(sel);
    if (const std::shared_ptr<metal::Layer::Drawable> shown = drawable_of(drawable)) {
        timespec media{};
        clock_gettime(kUptimeClock, &media);
        const double ahead =
            media_time - (static_cast<double>(media.tv_sec) + static_cast<double>(media.tv_nsec) * 1e-9);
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
void buffer_wait_scheduled(Id self, Sel) { commands_of(self).WaitUntilScheduled(); }
void buffer_enqueue(Id, Sel) {}
std::uint64_t buffer_status(Id self, Sel) { return static_cast<std::uint64_t>(commands_of(self).status()); }
Id buffer_error(Id, Sel) { return nullptr; }
Id buffer_queue(Id self, Sel) { return state<BufferState>(self)->queue.object; }

constexpr std::uint64_t kLoadClear = 2, kStoreStore = 1;

void assign(Id& held, Id value) {
    if (value != nullptr) objc::retain(value);
    objc::release(std::exchange(held, value));
}

template <typename T, Id T::* Field>
Id get_object(Id self, Sel) {
    return fields<T>(self).*Field;
}
template <typename T, Id T::* Field>
void set_object(Id self, Sel, Id value) {
    assign(fields<T>(self).*Field, value);
}
template <typename T, std::uint64_t T::* Field>
std::uint64_t get_whole(Id self, Sel) {
    return fields<T>(self).*Field;
}
template <typename T, std::uint64_t T::* Field>
void set_whole(Id self, Sel, std::uint64_t value) {
    fields<T>(self).*Field = value;
}

ak::Insets attachment_clear_color(Id self, Sel) { return fields<AttachmentState>(self).clear_color; }
void attachment_set_clear_color(Id self, Sel, ak::Insets color) { fields<AttachmentState>(self).clear_color = color; }
double attachment_clear_depth(Id self, Sel) { return fields<AttachmentState>(self).clear_depth; }
void attachment_set_clear_depth(Id self, Sel, double depth) { fields<AttachmentState>(self).clear_depth = depth; }

Id new_attachment(std::uint64_t load, std::uint64_t store, double alpha, double depth) {
    Id attachment = fnd::make_instance(g_attachment_class);
    AttachmentState& made = fields<AttachmentState>(attachment);
    made.load = load;
    made.store = store;
    made.clear_color.right = alpha;
    made.clear_depth = depth;
    return attachment;
}

Id pass_make(Id cls, Sel) { return keep(fnd::make_instance(fnd::as_class(cls))); }
Id pass_colors(Id self, Sel) {
    Id& colors = fields<PassState>(self).colors;
    if (colors == nullptr) colors = fnd::make_instance(g_attachments_class);
    return colors;
}
// Depth and stencil clear by default and are not kept; colour is kept.
template <Id PassState::* Field>
Id pass_depth_stencil(Id self, Sel) {
    Id& attachment = fields<PassState>(self).*Field;
    if (attachment == nullptr) attachment = new_attachment(kLoadClear, 0, 0.0, 1.0);
    return attachment;
}

Id attachments_get(Id self, Sel, std::uint64_t index) {
    if (index >= metal::kMaxColorAttachments) return nullptr;
    Id& attachment = fields<AttachmentsState>(self).at[index];
    if (attachment == nullptr) attachment = new_attachment(0, kStoreStore, 1.0, 0.0);
    return attachment;
}
void attachments_set(Id self, Sel, Id attachment, std::uint64_t index) {
    if (index < metal::kMaxColorAttachments) assign(fields<AttachmentsState>(self).at[index], attachment);
}

}  // namespace

CommandBuffer& commands_of(Id buffer) { return *state<BufferState>(buffer)->commands; }

bool on_commit(Id buffer, std::shared_ptr<const metal::CommitHook> hook) {
    if (!is_kind(buffer, g_buffer_class)) return false;
    BufferState& held = *state<BufferState>(buffer);
    if (held.committed) return false;
    held.commands->OnCommit(std::move(hook));
    return true;
}

bool present_on(Id buffer, std::shared_ptr<metal::Layer::Drawable> drawable, int window) {
    if (!is_kind(buffer, g_buffer_class)) return false;
    BufferState& held = *state<BufferState>(buffer);
    if (held.committed) return false;
    held.commands->PresentDrawable(std::move(drawable));
    held.windows.push_back(window);
    return true;
}

Id new_command_queue(Id device) {
    auto queue = CommandQueue::Create(device_of(device), encodes_on_worker());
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
        .method(
            "copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:"
            "destinationBytesPerRow:destinationBytesPerImage:",
            blit_texture_to_buffer)
        .method(
            "copyFromBuffer:sourceOffset:sourceBytesPerRow:sourceBytesPerImage:sourceSize:toTexture:"
            "destinationSlice:destinationLevel:destinationOrigin:",
            blit_buffer_to_texture)
        .method("copyFromBuffer:sourceOffset:toBuffer:destinationOffset:size:", blit_buffer_to_buffer);
    add_blit_methods(blit);
    g_blit_class = blit.finish();

    using A = AttachmentState;
    Builder attachment = descriptor_class("MTLRenderPassAttachmentDescriptor", &dealloc<A>);
    attachment.method("texture", get_object<A, &A::texture>)
        .method("setTexture:", set_object<A, &A::texture>)
        .method("resolveTexture", get_object<A, &A::resolve_texture>)
        .method("setResolveTexture:", set_object<A, &A::resolve_texture>)
        .method("level", get_whole<A, &A::level>)
        .method("setLevel:", set_whole<A, &A::level>)
        .method("slice", get_whole<A, &A::slice>)
        .method("setSlice:", set_whole<A, &A::slice>)
        .method("depthPlane", get_whole<A, &A::depth_plane>)
        .method("setDepthPlane:", set_whole<A, &A::depth_plane>)
        .method("resolveLevel", get_whole<A, &A::resolve_level>)
        .method("setResolveLevel:", set_whole<A, &A::resolve_level>)
        .method("resolveSlice", get_whole<A, &A::resolve_slice>)
        .method("setResolveSlice:", set_whole<A, &A::resolve_slice>)
        .method("resolveDepthPlane", get_whole<A, &A::resolve_depth_plane>)
        .method("setResolveDepthPlane:", set_whole<A, &A::resolve_depth_plane>)
        .method("loadAction", get_whole<A, &A::load>)
        .method("setLoadAction:", set_whole<A, &A::load>)
        .method("storeAction", get_whole<A, &A::store>)
        .method("setStoreAction:", set_whole<A, &A::store>)
        .method("clearStencil", get_whole<A, &A::clear_stencil>)
        .method("setClearStencil:", set_whole<A, &A::clear_stencil>)
        .method("clearColor", attachment_clear_color)
        .method("setClearColor:", attachment_set_clear_color)
        .method("clearDepth", attachment_clear_depth)
        .method("setClearDepth:", attachment_set_clear_depth);
    g_attachment_class = attachment.finish();

    Builder attachments = descriptor_class("MTLRenderPassColorAttachmentDescriptorArray", &dealloc<AttachmentsState>);
    attachments.method("objectAtIndexedSubscript:", attachments_get)
        .method("setObject:atIndexedSubscript:", attachments_set);
    g_attachments_class = attachments.finish();

    using P = PassState;
    Builder pass = descriptor_class("MTLRenderPassDescriptor", &dealloc<P>);
    pass.cmethod("renderPassDescriptor", pass_make)
        .method("colorAttachments", pass_colors)
        .method("depthAttachment", pass_depth_stencil<&P::depth>)
        .method("setDepthAttachment:", set_object<P, &P::depth>)
        .method("stencilAttachment", pass_depth_stencil<&P::stencil>)
        .method("setStencilAttachment:", set_object<P, &P::stencil>)
        .method("visibilityResultBuffer", get_object<P, &P::visibility>)
        .method("setVisibilityResultBuffer:", set_object<P, &P::visibility>)
        .method("renderTargetArrayLength", get_whole<P, &P::array_length>)
        .method("setRenderTargetArrayLength:", set_whole<P, &P::array_length>);
    g_pass_class = pass.finish();
}

}  // namespace nightcap::darwin::mtl
