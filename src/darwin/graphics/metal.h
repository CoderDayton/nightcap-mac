// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_DARWIN_METAL_H_
#define NIGHTCAP_DARWIN_METAL_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

#include "foundation/fnd.h"
#include "nightcap/base/result.h"
#include "nightcap/graphics/damage.h"
#include "nightcap/graphics/surface_commits.h"

namespace nightcap::metal {
class Buffer;
class CommandBuffer;
struct CommitHook;
class ComputePipeline;
struct DepthStencil;
class Device;
class Function;
class RenderPipeline;
class Sampler;
class Texture;
struct TextureRegion;
}

namespace nightcap::darwin::mtl {

// The one MTLDevice, or nil when Metal is off or no Vulkan device works.
// Not retained for the caller.
fnd::Id shared_device();
fnd::Id made_shared_device();
void forget_device_failure_for_testing();
void texture_overrides_new_frame();

void add_layer_methods(fnd::Builder& metal_layer);
// Before a backend window is destroyed: its Metal layers let go of it.
// 0 is every window.
void close_layers(int window);
// After its view's window moved to another backend window: a layer asks for that one on its next drawable.
void forget_layers(int window);
void settle_frames();
// The window system asked backend `window` for a frame: a window whose layers present on surfaces of their
// own commits its own surface, or SDL never takes an interactive resize.
void expose_window(int window);
// Views moved, hid, or came and went: split windows' surfaces follow, drawn or not.
void sync_layers();
// Cuts split windows to their pictures where the window system can't show clear parts. True while more reads are due.
bool cut_windows();
// The layers and painted views whose surfaces show over their window's own, bottom first.
std::vector<fnd::Id> layers_over_window();
// Shows CPU-drawn XRGB pixels (the window's size in pixels) on backend `window`'s own surface, under its layers.
// Fails off Wayland, or where one layer presents on that surface and no overlay needs one of its own.
graphics::PaintResult present_window_pixels(int window, const std::uint32_t* pixels, int width, int height,
                                            std::size_t stride, const graphics::Damage& damage, bool opaque);
// Shows the visible part of `view` on a surface of its own, stacked among the window's layers as the views are.
// Does nothing, and loses `damage`, until `present_window_pixels` has succeeded once for the window.
void present_view_pixels(fnd::Id view, int window, const std::uint32_t* pixels, int width, int height,
                         std::size_t stride, const graphics::Damage& damage, bool opaque);
void drop_view_pixels(fnd::Id view);

#if NIGHTCAP_HAVE_METAL

// MTLOrigin and MTLSize, and MTLRegion.
struct Triple {
    std::uint64_t x, y, z;
};
struct Region {
    Triple origin, size;
};
// MTLViewport and MTLScissorRect.
struct ViewportRect {
    double x, y, width, height, near, far;
};
struct ScissorRect {
    std::uint64_t x, y, width, height;
};

// An object a Metal object keeps alive, as Metal's own keep their device.
// Declared first in a state, so it outlives what was made from it.
struct Retained {
    fnd::Id object = nullptr;
    ~Retained() { objc::release(object); }
};

template <typename T>
void dealloc(fnd::Id self, fnd::Sel) {
    delete fnd::state<T>(self);
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

template <typename T>
fnd::Id make(fnd::Class cls, T* held) {
    fnd::Id object = fnd::make_instance(cls);
    fnd::state_slot(object) = held;
    return object;
}

template <typename T>
void dealloc_inline(fnd::Id self, fnd::Sel) {
    std::destroy_at(fnd::state<T>(self));
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

template <typename T>
fnd::Id make_inline(fnd::Class cls) {
    const std::size_t size = objc::class_instance_size(cls);
    const std::size_t at = (size + alignof(T) - 1) & ~(alignof(T) - 1);
    fnd::Id object = objc::instance_create(cls, at - size + sizeof(T));
    fnd::state_slot(object) = new (reinterpret_cast<char*>(object) + at) T;
    return object;
}

template <typename T>
fnd::Id device_getter(fnd::Id self, fnd::Sel) {
    return fnd::state<T>(self)->device.object;
}

fnd::Builder object_class(const char* name, void (*destroy)(fnd::Id, fnd::Sel));
// A class whose instances are a bag of properties (ak::define_props).
fnd::Builder descriptor_class(const char* name);
fnd::Builder descriptor_class(const char* name, void (*destroy)(fnd::Id, fnd::Sel));

std::shared_ptr<metal::Device> device_of(fnd::Id device);
std::shared_ptr<metal::Texture> texture_of(fnd::Id texture);
const std::shared_ptr<metal::Texture>* plain_texture_of(fnd::Id texture);
std::shared_ptr<metal::Texture> game_texture_of(fnd::Id texture);
const std::shared_ptr<metal::Buffer>& buffer_of(fnd::Id buffer);
// An MTLTexture the caller owns.
fnd::Id new_texture(fnd::Id device, std::shared_ptr<metal::Texture> texture);

void note_blit_upload(fnd::Id texture, std::uint64_t slice, std::uint64_t level, Triple origin, Triple size,
                      const std::shared_ptr<metal::Buffer>& source, std::uint64_t offset, std::uint64_t bytes_per_row,
                      metal::CommandBuffer& commands);

// MTLOrigin and MTLSize as a copy region. Values no texture could have
// stay out of range, so the copy is refused, not wrapped.
metal::TextureRegion region_of(std::uint64_t slice, std::uint64_t level, Triple origin, Triple size);
std::uint32_t clamp32(std::uint64_t value);

Result<void> run_now(fnd::Id device, const std::function<Result<void>(metal::CommandBuffer&)>& encode);
bool encodes_on_worker();

void define_command_classes();
void define_layer_classes();
void define_shader_classes();
void add_library_methods(fnd::Builder& device);
std::shared_ptr<metal::Function> function_of(fnd::Id function);
// Logs `text` and, where the caller asked for one, gives it as an NSError.
void report_error(fnd::Id* error, const std::string& text, bool log = true);

void define_pipeline_classes();
void add_pipeline_methods(fnd::Builder& device);
const std::shared_ptr<metal::RenderPipeline>& render_pipeline_of(fnd::Id state);
std::shared_ptr<metal::ComputePipeline> compute_pipeline_of(fnd::Id state);
std::shared_ptr<const metal::DepthStencil> depth_stencil_of(fnd::Id state);
const std::shared_ptr<metal::Sampler>& sampler_of(fnd::Id state);

// Every encoder's state: its command buffer, and a compute encoder's pipeline.
struct EncoderState {
    Retained buffer;
    std::shared_ptr<metal::ComputePipeline> pipeline;
    // The buffer's commands, which live as long as `buffer`.
    metal::CommandBuffer* commands = nullptr;
};
metal::CommandBuffer& commands_of(fnd::Id command_buffer);
// False when `command_buffer` is not one the client made, or was committed.
bool on_commit(fnd::Id command_buffer, std::shared_ptr<const metal::CommitHook> hook);
inline metal::CommandBuffer& encoder_commands(fnd::Id encoder) { return *fnd::state<EncoderState>(encoder)->commands; }
// Logs a failed call. A call that fails does so every frame: each reason is
// logged once.
void report_failure(const char* what, const Result<void>& result);
void add_render_methods(fnd::Builder& encoder);
void add_blit_methods(fnd::Builder& encoder);
void add_compute_methods(fnd::Builder& command_buffer);
void define_encoder_classes();
fnd::Id new_command_queue(fnd::Id device);

#endif

}

#if NIGHTCAP_HAVE_METAL
namespace nightcap::darwin::fnd {
template <>
struct Enc<mtl::Triple> {
    static constexpr const char* code = "{?=QQQ}";
    static constexpr std::size_t size = sizeof(mtl::Triple);
};
template <>
struct Enc<mtl::Region> {
    static constexpr const char* code = "{?={?=QQQ}{?=QQQ}}";
    static constexpr std::size_t size = sizeof(mtl::Region);
};
template <>
struct Enc<mtl::ViewportRect> {
    static constexpr const char* code = "{?=dddddd}";
    static constexpr std::size_t size = sizeof(mtl::ViewportRect);
};
template <>
struct Enc<mtl::ScissorRect> {
    static constexpr const char* code = "{?=QQQQ}";
    static constexpr std::size_t size = sizeof(mtl::ScissorRect);
};
}
#endif

#endif
