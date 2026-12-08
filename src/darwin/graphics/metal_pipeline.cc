// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// The pipeline, depth-stencil and sampler states and their descriptors.

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>

#include "appkit/ak.h"
#include "metal.h"
#include "nightcap/perf/trace.h"
#include "nightcap/metal/pipeline.h"

namespace nightcap::darwin::mtl {
namespace {

using namespace fnd;

Class g_render_state_class, g_compute_state_class, g_depth_state_class, g_sampler_state_class;
Class g_color_class, g_colors_class, g_attribute_class, g_attributes_class, g_layout_class, g_layouts_class;

struct RenderStateHeld {
    Retained device;
    std::shared_ptr<metal::RenderPipeline> pipeline;
};
struct ComputeStateHeld {
    Retained device;
    std::shared_ptr<metal::ComputePipeline> pipeline;
};
struct DepthStateHeld {
    Retained device;
    std::shared_ptr<const metal::DepthStencil> state;
};
struct SamplerStateHeld {
    Retained device;
    std::shared_ptr<metal::Sampler> sampler;
};

std::uint64_t whole(Id object, const char* key) {
    const double value = ak::number_prop(object, key);
    return value > 0 ? static_cast<std::uint64_t>(value) : 0;
}
std::uint32_t whole32(Id object, const char* key) { return clamp32(whole(object, key)); }

// A descriptor's indexed array: the element at an index is made, with its
// class's defaults, when first asked for.
template <Class* element, std::size_t limit>
Id array_get(Id self, Sel, std::uint64_t index) {
    if (index >= limit) return nullptr;
    const std::string key = std::to_string(index);
    Id item = ak::object_prop(self, key.c_str());
    if (item == nullptr) {
        item = cmsg(*element, "new");
        ak::set_object_prop(self, key.c_str(), item);
        objc::release(item);
    }
    return item;
}
template <std::size_t limit>
void array_set(Id self, Sel, Id item, std::uint64_t index) {
    if (index < limit) ak::set_object_prop(self, std::to_string(index).c_str(), item);
}
// Null for an index nothing was set at: the element's defaults apply.
Id array_item(Id array, std::size_t index) {
    return array == nullptr ? nullptr : ak::object_prop(array, std::to_string(index).c_str());
}

Id with_array(Id self, const char* key, Class array) {
    Id made = cmsg(array, "new");
    ak::set_object_prop(self, key, made);
    objc::release(made);
    return self;
}

Id color_init(Id self, Sel) {
    ak::set_number_prop(self, "sourceRGBBlendFactor", 1);
    ak::set_number_prop(self, "sourceAlphaBlendFactor", 1);
    ak::set_number_prop(self, "writeMask", 0xF);
    return self;
}
Id layout_init(Id self, Sel) {
    ak::set_number_prop(self, "stepFunction", 1);
    ak::set_number_prop(self, "stepRate", 1);
    return self;
}
Id vertex_descriptor_init(Id self, Sel) {
    with_array(self, "attributes", g_attributes_class);
    return with_array(self, "layouts", g_layouts_class);
}
Id vertex_descriptor_make(Id cls, Sel) { return keep(msg(msg(cls, "alloc"), "init")); }
Id render_descriptor_init(Id self, Sel) {
    ak::set_number_prop(self, "sampleCount", 1);
    return with_array(self, "colorAttachments", g_colors_class);
}
Id stencil_init(Id self, Sel) {
    ak::set_number_prop(self, "stencilCompareFunction", 7);
    ak::set_number_prop(self, "readMask", 0xFFFFFFFFU);
    ak::set_number_prop(self, "writeMask", 0xFFFFFFFFU);
    return self;
}
Id depth_descriptor_init(Id self, Sel) {
    ak::set_number_prop(self, "depthCompareFunction", 7);
    return self;
}
Id sampler_descriptor_init(Id self, Sel) {
    ak::set_number_prop(self, "maxAnisotropy", 1);
    ak::set_number_prop(self, "lodMaxClamp", 3.4028235e38);
    ak::set_number_prop(self, "normalizedCoordinates", 1);
    return self;
}

// Metal's lod clamps are floats, which the property table does not hold.
float lod_min(Id self, Sel) { return static_cast<float>(ak::number_prop(self, "lodMinClamp")); }
float lod_max(Id self, Sel) { return static_cast<float>(ak::number_prop(self, "lodMaxClamp")); }
void set_lod_min(Id self, Sel, float value) { ak::set_number_prop(self, "lodMinClamp", value); }
void set_lod_max(Id self, Sel, float value) { ak::set_number_prop(self, "lodMaxClamp", value); }

metal::RenderPipelineDescriptor read_render_descriptor(Id descriptor) {
    metal::RenderPipelineDescriptor out;
    if (Id label = ak::object_prop(descriptor, "label"); label != nullptr) out.label = utf8_of(label);
    out.vertex = function_of(ak::object_prop(descriptor, "vertexFunction"));
    out.fragment = function_of(ak::object_prop(descriptor, "fragmentFunction"));
    Id colors = ak::object_prop(descriptor, "colorAttachments");
    for (std::size_t i = 0; i < out.colors.size(); ++i) {
        Id color = array_item(colors, i);
        if (color == nullptr) continue;
        metal::ColorTarget& target = out.colors[i];
        target.pixel_format = whole(color, "pixelFormat");
        target.blending = ak::number_prop(color, "blendingEnabled") != 0;
        target.source_rgb = whole(color, "sourceRGBBlendFactor");
        target.destination_rgb = whole(color, "destinationRGBBlendFactor");
        target.source_alpha = whole(color, "sourceAlphaBlendFactor");
        target.destination_alpha = whole(color, "destinationAlphaBlendFactor");
        target.rgb_operation = whole(color, "rgbBlendOperation");
        target.alpha_operation = whole(color, "alphaBlendOperation");
        target.write_mask = whole(color, "writeMask");
    }
    out.depth_format = whole(descriptor, "depthAttachmentPixelFormat");
    out.stencil_format = whole(descriptor, "stencilAttachmentPixelFormat");
    // The count has had two names; a client sets one of them.
    out.sample_count = std::max({1U, whole32(descriptor, "sampleCount"), whole32(descriptor, "rasterSampleCount")});
    out.alpha_to_coverage = ak::number_prop(descriptor, "alphaToCoverageEnabled") != 0;
    Id vertices = ak::object_prop(descriptor, "vertexDescriptor");
    if (vertices == nullptr) return out;
    Id attributes = ak::object_prop(vertices, "attributes");
    for (std::size_t i = 0; i < out.attributes.size(); ++i) {
        Id attribute = array_item(attributes, i);
        if (attribute == nullptr) continue;
        out.attributes[i] = {
            whole(attribute, "format"), whole32(attribute, "offset"), whole32(attribute, "bufferIndex")};
    }
    Id layouts = ak::object_prop(vertices, "layouts");
    for (std::size_t i = 0; i < out.layouts.size(); ++i) {
        Id layout = array_item(layouts, i);
        if (layout == nullptr) continue;
        out.layouts[i] = {whole32(layout, "stride"), whole(layout, "stepFunction")};
    }
    return out;
}

Id device_new_render_state(Id self, Sel, Id descriptor, Id* error) {
    const perf::TraceScope zone(perf::ActiveProfileTrace(), "newRenderPipelineState", "metal");
    if (error != nullptr) *error = nullptr;
    if (descriptor == nullptr) return nullptr;
    auto pipeline = metal::RenderPipeline::Create(device_of(self), read_render_descriptor(descriptor));
    if (!pipeline) {
        report_error(error, "newRenderPipelineStateWithDescriptor: " + pipeline.error().message);
        return nullptr;
    }
    std::shared_ptr<metal::RenderPipeline> held = std::move(*pipeline);
    static const bool warm = [] {
        const char* value = std::getenv("NIGHTCAP_PIPELINE_WARM");
        return value == nullptr || std::string_view(value) != "0";
    }();
    if (warm) metal::RenderPipeline::Warm(held);
    return make(g_render_state_class, new RenderStateHeld{{objc::retain(self)}, std::move(held)});
}

Id device_new_compute_state(Id self, Sel, Id function, Id* error) {
    const perf::TraceScope zone(perf::ActiveProfileTrace(), "newComputePipelineState", "metal");
    if (error != nullptr) *error = nullptr;
    auto pipeline = metal::ComputePipeline::Create(device_of(self), function_of(function));
    if (!pipeline) {
        report_error(error, "newComputePipelineStateWithFunction: " + pipeline.error().message);
        return nullptr;
    }
    return make(g_compute_state_class, new ComputeStateHeld{{objc::retain(self)}, std::move(*pipeline)});
}

std::optional<metal::StencilFace> read_stencil(Id face) {
    if (face == nullptr) return std::nullopt;
    return metal::StencilFace{
        whole(face, "stencilCompareFunction"),
        whole(face, "stencilFailureOperation"),
        whole(face, "depthFailureOperation"),
        whole(face, "depthStencilPassOperation"),
        whole32(face, "readMask"),
        whole32(face, "writeMask")};
}

Id device_new_depth_state(Id self, Sel, Id descriptor) {
    if (descriptor == nullptr) return nullptr;
    auto state = std::make_shared<metal::DepthStencil>();
    state->depth_compare = whole(descriptor, "depthCompareFunction");
    state->depth_write = ak::number_prop(descriptor, "depthWriteEnabled") != 0;
    state->front = read_stencil(ak::object_prop(descriptor, "frontFaceStencil"));
    state->back = read_stencil(ak::object_prop(descriptor, "backFaceStencil"));
    return make(g_depth_state_class, new DepthStateHeld{{objc::retain(self)}, std::move(state)});
}

Id device_new_sampler_state(Id self, Sel, Id descriptor) {
    if (descriptor == nullptr) return nullptr;
    metal::SamplerDescriptor out;
    out.min_filter = whole(descriptor, "minFilter");
    out.mag_filter = whole(descriptor, "magFilter");
    out.mip_filter = whole(descriptor, "mipFilter");
    out.address_s = whole(descriptor, "sAddressMode");
    out.address_t = whole(descriptor, "tAddressMode");
    out.address_r = whole(descriptor, "rAddressMode");
    out.max_anisotropy = whole(descriptor, "maxAnisotropy");
    out.lod_min = lod_min(descriptor, nullptr);
    out.lod_max = lod_max(descriptor, nullptr);
    out.compare = whole(descriptor, "compareFunction");
    auto sampler = metal::Sampler::Create(device_of(self), out);
    if (!sampler) {
        report_error(nullptr, "newSamplerStateWithDescriptor: " + sampler.error().message);
        return nullptr;
    }
    return make(g_sampler_state_class, new SamplerStateHeld{{objc::retain(self)}, std::move(*sampler)});
}

// What Metal reports for an Intel Mac's GPU.
std::uint64_t compute_execution_width(Id, Sel) { return 32; }
std::uint64_t compute_most_threads(Id, Sel) { return 1024; }

template <Class* element, std::size_t limit>
Class define_array(const char* name) {
    Builder array = descriptor_class(name);
    array.method("objectAtIndexedSubscript:", array_get<element, limit>)
        .method("setObject:atIndexedSubscript:", array_set<limit>);
    return array.finish();
}

}  // namespace

const std::shared_ptr<metal::RenderPipeline>& render_pipeline_of(Id state) {
    static const std::shared_ptr<metal::RenderPipeline> kNone;
    return is_kind(state, g_render_state_class) ? fnd::state<RenderStateHeld>(state)->pipeline : kNone;
}
std::shared_ptr<metal::ComputePipeline> compute_pipeline_of(Id state) {
    return is_kind(state, g_compute_state_class) ? fnd::state<ComputeStateHeld>(state)->pipeline : nullptr;
}
std::shared_ptr<const metal::DepthStencil> depth_stencil_of(Id state) {
    return is_kind(state, g_depth_state_class) ? fnd::state<DepthStateHeld>(state)->state : nullptr;
}
const std::shared_ptr<metal::Sampler>& sampler_of(Id state) {
    static const std::shared_ptr<metal::Sampler> kNone;
    return is_kind(state, g_sampler_state_class) ? fnd::state<SamplerStateHeld>(state)->sampler : kNone;
}

void add_pipeline_methods(Builder& device) {
    device.method("newRenderPipelineStateWithDescriptor:error:", device_new_render_state)
        .method("newComputePipelineStateWithFunction:error:", device_new_compute_state)
        .method("newDepthStencilStateWithDescriptor:", device_new_depth_state)
        .method("newSamplerStateWithDescriptor:", device_new_sampler_state);
}

void define_pipeline_classes() {
    Builder render = object_class("NightcapMTLRenderPipelineState", &dealloc<RenderStateHeld>);
    render.method("device", device_getter<RenderStateHeld>);
    g_render_state_class = render.finish();
    Builder compute = object_class("NightcapMTLComputePipelineState", &dealloc<ComputeStateHeld>);
    compute.method("device", device_getter<ComputeStateHeld>)
        .method("threadExecutionWidth", compute_execution_width)
        .method("maxTotalThreadsPerThreadgroup", compute_most_threads);
    g_compute_state_class = compute.finish();
    Builder depth = object_class("NightcapMTLDepthStencilState", &dealloc<DepthStateHeld>);
    depth.method("device", device_getter<DepthStateHeld>);
    g_depth_state_class = depth.finish();
    Builder sampler = object_class("NightcapMTLSamplerState", &dealloc<SamplerStateHeld>);
    sampler.method("device", device_getter<SamplerStateHeld>);
    g_sampler_state_class = sampler.finish();

    Builder color = descriptor_class("MTLRenderPipelineColorAttachmentDescriptor");
    color.method("init", color_init);
    ak::define_props(color, {{"pixelFormat", 'i'},
                             {"blendingEnabled", 'b', "isBlendingEnabled"},
                             {"sourceRGBBlendFactor", 'i'},
                             {"destinationRGBBlendFactor", 'i'},
                             {"sourceAlphaBlendFactor", 'i'},
                             {"destinationAlphaBlendFactor", 'i'},
                             {"rgbBlendOperation", 'i'},
                             {"alphaBlendOperation", 'i'},
                             {"writeMask", 'i'}});
    g_color_class = color.finish();
    g_colors_class =
        define_array<&g_color_class, metal::kColorTargets>("MTLRenderPipelineColorAttachmentDescriptorArray");

    Builder attribute = descriptor_class("MTLVertexAttributeDescriptor");
    ak::define_props(attribute, {{"format", 'i'}, {"offset", 'i'}, {"bufferIndex", 'i'}});
    g_attribute_class = attribute.finish();
    g_attributes_class =
        define_array<&g_attribute_class, metal::kVertexAttributes>("MTLVertexAttributeDescriptorArray");
    Builder layout = descriptor_class("MTLVertexBufferLayoutDescriptor");
    layout.method("init", layout_init);
    ak::define_props(layout, {{"stride", 'i'}, {"stepFunction", 'i'}, {"stepRate", 'i'}});
    g_layout_class = layout.finish();
    g_layouts_class = define_array<&g_layout_class, metal::kBufferSlots>("MTLVertexBufferLayoutDescriptorArray");
    Builder vertices = descriptor_class("MTLVertexDescriptor");
    vertices.method("init", vertex_descriptor_init).cmethod("vertexDescriptor", vertex_descriptor_make);
    ak::define_props(vertices, {{"attributes", '@'}, {"layouts", '@'}});
    vertices.finish();

    Builder pipeline = descriptor_class("MTLRenderPipelineDescriptor");
    pipeline.method("init", render_descriptor_init);
    ak::define_props(pipeline, {{"label", '@'},
                                {"vertexFunction", '@'},
                                {"fragmentFunction", '@'},
                                {"vertexDescriptor", '@'},
                                {"colorAttachments", '@'},
                                {"depthAttachmentPixelFormat", 'i'},
                                {"stencilAttachmentPixelFormat", 'i'},
                                {"sampleCount", 'i'},
                                {"rasterSampleCount", 'i'},
                                {"alphaToCoverageEnabled", 'b', "isAlphaToCoverageEnabled"},
                                {"alphaToOneEnabled", 'b', "isAlphaToOneEnabled"},
                                {"rasterizationEnabled", 'b', "isRasterizationEnabled"},
                                {"inputPrimitiveTopology", 'i'}});
    pipeline.finish();

    Builder stencil = descriptor_class("MTLStencilDescriptor");
    stencil.method("init", stencil_init);
    ak::define_props(stencil, {{"stencilCompareFunction", 'i'},
                               {"stencilFailureOperation", 'i'},
                               {"depthFailureOperation", 'i'},
                               {"depthStencilPassOperation", 'i'},
                               {"readMask", 'i'},
                               {"writeMask", 'i'}});
    stencil.finish();
    Builder depth_descriptor = descriptor_class("MTLDepthStencilDescriptor");
    depth_descriptor.method("init", depth_descriptor_init);
    ak::define_props(depth_descriptor, {{"label", '@'},
                                        {"depthCompareFunction", 'i'},
                                        {"depthWriteEnabled", 'b', "isDepthWriteEnabled"},
                                        {"frontFaceStencil", '@'},
                                        {"backFaceStencil", '@'}});
    depth_descriptor.finish();

    Builder sampler_descriptor = descriptor_class("MTLSamplerDescriptor");
    sampler_descriptor.method("init", sampler_descriptor_init)
        .method("lodMinClamp", lod_min)
        .method("setLodMinClamp:", set_lod_min)
        .method("lodMaxClamp", lod_max)
        .method("setLodMaxClamp:", set_lod_max);
    ak::define_props(sampler_descriptor, {{"label", '@'},
                                          {"minFilter", 'i'},
                                          {"magFilter", 'i'},
                                          {"mipFilter", 'i'},
                                          {"sAddressMode", 'i'},
                                          {"tAddressMode", 'i'},
                                          {"rAddressMode", 'i'},
                                          {"maxAnisotropy", 'i'},
                                          {"compareFunction", 'i'},
                                          {"normalizedCoordinates", 'b'},
                                          {"borderColor", 'i'}});
    sampler_descriptor.finish();

    Builder options = descriptor_class("MTLCompileOptions");
    ak::define_props(options, {{"fastMathEnabled", 'b'}, {"languageVersion", 'i'}, {"preprocessorMacros", '@'}});
    options.finish();
}

}
