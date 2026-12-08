// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// What the render, compute and blit encoders bind, draw and dispatch.

#include <cstdio>
#include <mutex>
#include <set>
#include <string>

#include "metal.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/metal/command.h"

namespace nightcap::darwin::mtl {
namespace {

using namespace fnd;
using air::Stage;
using metal::CommandBuffer;
using metal::Primitive;

Class g_compute_class;

CommandBuffer& commands(Id encoder) { return encoder_commands(encoder); }
void report(const char* what, const Result<void>& result) { report_failure(what, result); }

const std::shared_ptr<metal::Buffer>& find_buffer(void* handle, std::shared_ptr<metal::Buffer>&) {
    return buffer_of(static_cast<Id>(handle));
}
const std::shared_ptr<metal::Texture>& find_texture(void* handle, std::shared_ptr<metal::Texture>& keep) {
    const Id texture = static_cast<Id>(handle);
    if (const std::shared_ptr<metal::Texture>* plain = plain_texture_of(texture)) return *plain;
    keep = texture_of(texture);
    return keep;
}
const std::shared_ptr<metal::Sampler>& find_sampler(void* handle, std::shared_ptr<metal::Sampler>&) {
    return sampler_of(static_cast<Id>(handle));
}
const std::shared_ptr<metal::RenderPipeline>& find_pipeline(void* handle, std::shared_ptr<metal::RenderPipeline>&) {
    return render_pipeline_of(static_cast<Id>(handle));
}
const std::shared_ptr<const metal::DepthStencil>& find_depth_stencil(void* handle,
                                                                     std::shared_ptr<const metal::DepthStencil>& keep) {
    keep = depth_stencil_of(static_cast<Id>(handle));
    return keep;
}

void retain_handle(void* handle) { objc::retain(static_cast<Id>(handle)); }
void release_handle(void* handle) {
    attach_thread();
    objc::release(static_cast<Id>(handle));
}

template <Stage stage>
void set_buffer(Id self, Sel, Id buffer, std::uint64_t offset, std::uint64_t index) {
    commands(self).SetBuffer(stage, index, buffer, find_buffer, offset);
}
template <Stage stage>
void set_buffer_offset(Id self, Sel, std::uint64_t offset, std::uint64_t index) {
    commands(self).SetBufferOffset(stage, index, offset);
}
template <Stage stage>
void set_texture(Id self, Sel, Id texture, std::uint64_t index) {
    commands(self).SetTexture(stage, index, texture, find_texture);
}
template <Stage stage>
void set_sampler(Id self, Sel, Id sampler, std::uint64_t index) {
    commands(self).SetSampler(stage, index, sampler, find_sampler);
}

void render_set_pipeline(Id self, Sel, Id pipeline) { commands(self).SetRenderPipeline(pipeline, find_pipeline); }
void render_set_depth_stencil(Id self, Sel, Id state) { commands(self).SetDepthStencil(state, find_depth_stencil); }
void render_set_viewport(Id self, Sel, ViewportRect v) {
    commands(self).SetViewport({v.x, v.y, v.width, v.height, v.near, v.far});
}
void render_set_scissor(Id self, Sel, ScissorRect r) { commands(self).SetScissor(r.x, r.y, r.width, r.height); }
void render_set_cull(Id self, Sel, std::uint64_t mode) { commands(self).SetCullMode(mode); }
void render_set_winding(Id self, Sel, std::uint64_t winding) { commands(self).SetFrontFacing(winding); }
void render_set_depth_bias(Id self, Sel, float bias, float slope_scale, float clamp) {
    commands(self).SetDepthBias(bias, slope_scale, clamp);
}
// MTLDepthClipModeClamp and MTLTriangleFillModeLines are 1.
void render_set_depth_clip(Id self, Sel, std::uint64_t mode) { commands(self).SetDepthClamp(mode == 1); }
void render_set_fill(Id self, Sel, std::uint64_t mode) { commands(self).SetWireframe(mode == 1); }
void render_set_stencil_reference(Id self, Sel, std::uint32_t value) { commands(self).SetStencilReference(value); }

void render_draw(Id self, Sel, std::uint64_t primitive, std::uint64_t start, std::uint64_t count,
                 std::uint64_t instances, std::uint64_t base_instance) {
    report("drawPrimitives", commands(self).Draw(static_cast<Primitive>(primitive), clamp32(start), clamp32(count),
                                                 clamp32(instances), clamp32(base_instance)));
}
void render_draw_instanced(Id self, Sel, std::uint64_t primitive, std::uint64_t start, std::uint64_t count,
                           std::uint64_t instances) {
    render_draw(self, nullptr, primitive, start, count, instances, 0);
}
void render_draw_once(Id self, Sel, std::uint64_t primitive, std::uint64_t start, std::uint64_t count) {
    render_draw(self, nullptr, primitive, start, count, 1, 0);
}

void render_draw_indexed(Id self, Sel, std::uint64_t primitive, std::uint64_t count, std::uint64_t type, Id indices,
                         std::uint64_t offset, std::uint64_t instances, std::int64_t base_vertex,
                         std::uint64_t base_instance) {
    report("drawIndexedPrimitives",
           commands(self).DrawIndexed(static_cast<Primitive>(primitive), clamp32(count), type == 1, indices,
                                      find_buffer, offset, clamp32(instances), static_cast<std::int32_t>(base_vertex),
                                      clamp32(base_instance)));
}
void render_draw_indexed_instanced(Id self, Sel, std::uint64_t primitive, std::uint64_t count, std::uint64_t type,
                                   Id indices, std::uint64_t offset, std::uint64_t instances) {
    render_draw_indexed(self, nullptr, primitive, count, type, indices, offset, instances, 0, 0);
}
void render_draw_indexed_once(Id self, Sel, std::uint64_t primitive, std::uint64_t count, std::uint64_t type,
                              Id indices, std::uint64_t offset) {
    render_draw_indexed(self, nullptr, primitive, count, type, indices, offset, 1, 0, 0);
}

void debug_group(Id, Sel, Id) {}
void debug_group_end(Id, Sel) {}

Id buffer_compute_encoder(Id self, Sel) {
    commands_of(self).ResetKernelBindings();
    return keep(make(g_compute_class, new EncoderState{{objc::retain(self)}, nullptr, &commands_of(self)}));
}
void compute_set_pipeline(Id self, Sel, Id pipeline) {
    state<EncoderState>(self)->pipeline = compute_pipeline_of(pipeline);
}
void compute_dispatch(Id self, Sel, Triple groups, Triple threads) {
    report("dispatchThreadgroups",
           commands(self).Dispatch(state<EncoderState>(self)->pipeline,
                                   {clamp32(groups.x), clamp32(groups.y), clamp32(groups.z)},
                                   {clamp32(threads.x), clamp32(threads.y), clamp32(threads.z)}));
}
void compute_end(Id, Sel) {}

void blit_texture_to_texture(Id self, Sel, Id source, std::uint64_t slice, std::uint64_t level, Triple origin,
                             Triple size, Id target, std::uint64_t target_slice, std::uint64_t target_level,
                             Triple target_origin) {
    report("copyFromTexture:toTexture:",
           commands(self).CopyTextureToTexture(game_texture_of(source), region_of(slice, level, origin, size),
                                               game_texture_of(target),
                                               region_of(target_slice, target_level, target_origin, {})));
}

void blit_mipmaps(Id self, Sel, Id texture) {
    report("generateMipmapsForTexture", commands(self).GenerateMipmaps(game_texture_of(texture)));
}

void add_debug_methods(Builder& encoder) {
    encoder.method("pushDebugGroup:", debug_group)
        .method("popDebugGroup", debug_group_end)
        .method("insertDebugSignpost:", debug_group);
}

}  // namespace

void report_failure(const char* what, const Result<void>& result) {
    if (result) return;
    static std::mutex lock;
    static std::set<std::string> said;
    const std::lock_guard guard(lock);
    if (said.insert(result.error().message).second) {
        std::fprintf(stderr, "  [metal] %s: %s\n", what, result.error().message.c_str());
    }
}

void add_render_methods(Builder& encoder) {
    encoder.method("setRenderPipelineState:", render_set_pipeline)
        .method("setDepthStencilState:", render_set_depth_stencil)
        .method("setVertexBuffer:offset:atIndex:", set_buffer<Stage::kVertex>)
        .method("setVertexBufferOffset:atIndex:", set_buffer_offset<Stage::kVertex>)
        .method("setVertexTexture:atIndex:", set_texture<Stage::kVertex>)
        .method("setVertexSamplerState:atIndex:", set_sampler<Stage::kVertex>)
        .method("setFragmentBuffer:offset:atIndex:", set_buffer<Stage::kFragment>)
        .method("setFragmentBufferOffset:atIndex:", set_buffer_offset<Stage::kFragment>)
        .method("setFragmentTexture:atIndex:", set_texture<Stage::kFragment>)
        .method("setFragmentSamplerState:atIndex:", set_sampler<Stage::kFragment>)
        .method("setViewport:", render_set_viewport)
        .method("setScissorRect:", render_set_scissor)
        .method("setCullMode:", render_set_cull)
        .method("setFrontFacingWinding:", render_set_winding)
        .method("setDepthBias:slopeScale:clamp:", render_set_depth_bias)
        .method("setDepthClipMode:", render_set_depth_clip)
        .method("setTriangleFillMode:", render_set_fill)
        .method("setStencilReferenceValue:", render_set_stencil_reference)
        .method("drawPrimitives:vertexStart:vertexCount:", render_draw_once)
        .method("drawPrimitives:vertexStart:vertexCount:instanceCount:", render_draw_instanced)
        .method("drawPrimitives:vertexStart:vertexCount:instanceCount:baseInstance:", render_draw)
        .method("drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:", render_draw_indexed_once)
        .method("drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:instanceCount:",
                render_draw_indexed_instanced)
        .method(
            "drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:instanceCount:baseVertex:"
            "baseInstance:",
            render_draw_indexed);
    add_debug_methods(encoder);
}

void add_blit_methods(Builder& encoder) {
    encoder.method("generateMipmapsForTexture:", blit_mipmaps)
        .method(
            "copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toTexture:destinationSlice:"
            "destinationLevel:destinationOrigin:",
            blit_texture_to_texture);
    add_debug_methods(encoder);
}

void add_compute_methods(Builder& command_buffer) {
    command_buffer.method("computeCommandEncoder", buffer_compute_encoder);
    add_debug_methods(command_buffer);
}

void define_encoder_classes() {
    metal::SetHandleHooks({retain_handle, release_handle});
    Builder compute = object_class("NightcapMTLComputeCommandEncoder", &dealloc<EncoderState>);
    compute.method("setComputePipelineState:", compute_set_pipeline)
        .method("setBuffer:offset:atIndex:", set_buffer<Stage::kKernel>)
        .method("setBufferOffset:atIndex:", set_buffer_offset<Stage::kKernel>)
        .method("setTexture:atIndex:", set_texture<Stage::kKernel>)
        .method("setSamplerState:atIndex:", set_sampler<Stage::kKernel>)
        .method("dispatchThreadgroups:threadsPerThreadgroup:", compute_dispatch)
        .method("endEncoding", compute_end);
    add_debug_methods(compute);
    g_compute_class = compute.finish();
}

}
