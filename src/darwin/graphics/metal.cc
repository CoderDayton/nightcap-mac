// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Metal.framework as a host library: the Objective-C faces of Nightcap::Metal.
// This file has the device, buffers and textures; metal_command.cc the queue
// and encoders; metal_layer.cc CAMetalLayer's drawables. A message none of
// them implements is logged once and answers nil, which is how the next
// thing to build shows up.

#include "metal.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <functional>
#include <utility>
#include <mutex>
#include <string>
#include <optional>
#include <string_view>
#include <vector>

#include "appkit/ak.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/metal_texture.h"
#include "nightcap/darwin/texture_overrides.h"
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
#include "opengl_textures.h"
#endif
#include "registry.h"

#if NIGHTCAP_HAVE_METAL
#include "nightcap/metal/bloom.h"
#include "nightcap/metal/command.h"
#include "nightcap/metal/resources.h"
#include "nightcap/metal/upscale.h"
#include "nightcap/graphics/host_vulkan_drivers.h"
#include "nightcap/graphics/vulkan_device.h"
#include "metal_layer.h"
#endif
#include "nightcap/perf/trace.h"
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
#include "nightcap/graphics/texture_override.h"
#endif

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {
std::atomic<bool> g_encode_on_worker{false};
}

void set_metal_encode_thread(bool on) { g_encode_on_worker.store(on, std::memory_order_relaxed); }

void set_metal_scene_upscaling([[maybe_unused]] bool on, [[maybe_unused]] upscale::UpscalerKind kind,
                               [[maybe_unused]] std::function<void()> give_up) {
#if NIGHTCAP_HAVE_METAL
    metal::SetSceneUpscaling(on, kind, std::move(give_up));
#endif
}

void set_metal_render_scale([[maybe_unused]] int percent, [[maybe_unused]] const std::filesystem::path& pack) {
#if NIGHTCAP_HAVE_METAL
    if (percent < 100 && !pack.empty()) metal::LoadScaledShaders(pack);
    metal::SetSceneRenderScale(percent);
#endif
}

void set_metal_scene_anti_aliasing([[maybe_unused]] upscale::UpscalerKind kind) {
#if NIGHTCAP_HAVE_METAL
    metal::SetSceneAntiAliasing(kind);
#endif
}

void set_metal_scene_smaa() {
#if NIGHTCAP_HAVE_METAL
    metal::SetSceneSmaa(true);
#endif
}

void set_metal_scene_sharpness([[maybe_unused]] int percent) {
#if NIGHTCAP_HAVE_METAL
    metal::SetSceneSharpness(static_cast<float>(percent) / 100.0F);
#endif
}

void set_metal_bloom([[maybe_unused]] int percent, [[maybe_unused]] int threshold_percent,
                     [[maybe_unused]] const std::filesystem::path& pack) {
#if NIGHTCAP_HAVE_METAL
    metal::SetBloom(percent, threshold_percent, pack);
#endif
}

void set_metal_gpu([[maybe_unused]] const std::string& name) {
#if NIGHTCAP_HAVE_METAL
    graphics::SetPreferredGpu(name);
#endif
}

void prepare_metal_drivers() {
#if NIGHTCAP_HAVE_METAL
    if (metal_offered()) graphics::PrepareHostVulkanDrivers();
#endif
}

bool metal_offered() {
#if NIGHTCAP_HAVE_METAL
    const char* value = std::getenv("NIGHTCAP_METAL");
    return value == nullptr || std::string_view(value) != "0";
#else
    return false;
#endif
}

namespace mtl {

bool encodes_on_worker() { return g_encode_on_worker.load(std::memory_order_relaxed); }

#if NIGHTCAP_HAVE_METAL
namespace {

using namespace fnd;
using metal::Buffer;
using metal::Device;
using metal::StorageMode;
using metal::Texture;
using metal::TextureDescriptor;
using metal::TextureType;

Class g_device_class, g_buffer_class, g_texture_class;

struct DeviceState {
    std::shared_ptr<Device> device;
    std::mutex lock;
    std::shared_ptr<metal::CommandQueue> utility_queue;
};
struct BufferState {
    Retained device;
    std::shared_ptr<Buffer> buffer;
};
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
class ShownTexture final : public graphics::OverrideTarget {
public:
    ShownTexture(Id device, const TextureDescriptor& asked) : device_(device), asked_(asked) {}

    Result<void> Show(const graphics::Replacement& replacement) override;
    void Hide() override { shown_.store(nullptr, std::memory_order_release); }
    std::shared_ptr<Texture> get() const { return shown_.load(std::memory_order_acquire); }

private:
    Id device_;
    TextureDescriptor asked_;
    std::atomic<std::shared_ptr<Texture>> shown_;
};
#endif

struct TextureState {
    Retained device;
    std::shared_ptr<Texture> texture;
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
    std::shared_ptr<ShownTexture> shown;
    std::shared_ptr<graphics::TextureOverrideSession> session;
#endif
};

#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
std::atomic<std::shared_ptr<graphics::TextureOverrides>> g_texture_overrides;

std::optional<graphics::TexelLayout> override_layout(std::uint64_t pixel_format) {
    switch (pixel_format) {
    case 70:
    case 71: return graphics::TexelLayout::kRgba8;
    case 80:
    case 81: return graphics::TexelLayout::kBgra8;
    case 130:
    case 131: return graphics::TexelLayout::kBc1;
    case 132:
    case 133: return graphics::TexelLayout::kBc2;
    case 134:
    case 135: return graphics::TexelLayout::kBc3;
    default: return std::nullopt;
    }
}

void attach_override(Id device, Id texture, const graphics::TextureOverrides& overrides,
                     const TextureDescriptor& asked) {
    const std::optional<graphics::TexelLayout> layout = override_layout(asked.pixel_format);
    constexpr std::uint64_t kWritten = metal::kTextureUsageShaderWrite | metal::kTextureUsageRenderTarget;
    if (!layout || asked.type != TextureType::k2D || asked.depth != 1 || asked.array_length != 1 ||
        asked.sample_count != 1 || (asked.usage & kWritten) != 0) {
        return;
    }
    auto shown = std::make_shared<ShownTexture>(device, asked);
    std::unique_ptr<graphics::TextureOverrideSession> session =
        overrides.Attach({*layout, asked.width, asked.height, asked.mip_levels}, shown);
    if (session == nullptr) return;
    TextureState& held = *state<TextureState>(texture);
    held.shown = std::move(shown);
    held.session = std::move(session);
}

Result<void> ShownTexture::Show(const graphics::Replacement& replacement) {
    if (replacement.levels.empty()) return fail("the override has no pixels");
    const std::shared_ptr<Device> device = device_of(device_);
    TextureDescriptor made = asked_;
    made.width = replacement.levels.front().width;
    made.height = replacement.levels.front().height;
    made.mip_levels = static_cast<std::uint32_t>(replacement.levels.size());
    made.pixel_format = asked_.pixel_format % 2 == 1 ? 71 : 70;
    NIGHTCAP_TRY(texture, Texture::Create(device, made));
    std::uint64_t total = 0;
    for (const graphics::RgbaImage& level : replacement.levels) total += level.pixels.size();
    NIGHTCAP_TRY(staging, Buffer::CreateStaging(device, total));
    auto* out = static_cast<std::uint8_t*>(staging->contents());
    for (const graphics::RgbaImage& level : replacement.levels) {
        std::memcpy(out, level.pixels.data(), level.pixels.size());
        out += level.pixels.size();
    }
    const std::shared_ptr<Buffer> source = std::move(staging);
    const std::shared_ptr<Texture> target = std::move(texture);
    const Result<void> uploaded = run_now(device_, [&](metal::CommandBuffer& commands) -> Result<void> {
        std::uint64_t offset = 0;
        for (std::size_t i = 0; i < replacement.levels.size(); ++i) {
            const graphics::RgbaImage& level = replacement.levels[i];
            NIGHTCAP_TRY_VOID(commands.CopyBufferToTexture(source, offset, level.width * 4, target,
                                                           region_of(0, i, {0, 0, 0}, {level.width, level.height, 1})));
            offset += level.pixels.size();
        }
        return {};
    });
    if (!uploaded) return uploaded;
    shown_.store(target, std::memory_order_release);
    return {};
}
#endif

const Device& dev(Id self) { return *state<DeviceState>(self)->device; }

Id device_name(Id self, Sel) { return string_utf8(dev(self).capabilities().name); }
bool device_supports_feature_set(Id, Sel, std::uint64_t set) { return metal::SupportsFeatureSet(set); }
bool device_supports_family(Id, Sel, std::uint64_t family) { return metal::SupportsFamily(family); }
bool device_supports_sample_count(Id self, Sel, std::uint64_t count) {
    return metal::SupportsSampleCount(dev(self).capabilities(), count);
}
bool device_depth24(Id self, Sel) { return dev(self).capabilities().depth24_stencil8; }
bool device_low_power(Id self, Sel) { return dev(self).capabilities().low_power; }
bool device_unified(Id self, Sel) { return dev(self).capabilities().unified_memory; }
bool device_no(Id, Sel) { return false; }
std::uint64_t device_max_buffer(Id self, Sel) { return dev(self).capabilities().max_buffer_length; }
std::uint64_t device_working_set(Id self, Sel) { return dev(self).capabilities().recommended_working_set; }
std::uint64_t device_allocated(Id self, Sel) { return dev(self).allocated_bytes(); }
// MTLArgumentBuffersTier1, what an Intel Mac's GPU reports.
std::uint64_t device_argument_buffers(Id, Sel) { return 0; }

std::uint32_t clamp32(double value) {
    if (!(value > 0)) return 0;
    return value >= 4294967295.0 ? 0xFFFFFFFFU : static_cast<std::uint32_t>(value);
}

TextureDescriptor read_descriptor(Id descriptor) {
    TextureDescriptor out;
    out.type = static_cast<TextureType>(static_cast<std::uint64_t>(ak::number_prop(descriptor, "textureType")));
    out.pixel_format = static_cast<std::uint64_t>(ak::number_prop(descriptor, "pixelFormat"));
    out.width = clamp32(ak::number_prop(descriptor, "width"));
    out.height = clamp32(ak::number_prop(descriptor, "height"));
    out.depth = clamp32(ak::number_prop(descriptor, "depth"));
    out.mip_levels = clamp32(ak::number_prop(descriptor, "mipmapLevelCount"));
    out.sample_count = clamp32(ak::number_prop(descriptor, "sampleCount"));
    out.array_length = clamp32(ak::number_prop(descriptor, "arrayLength"));
    out.usage = static_cast<std::uint64_t>(ak::number_prop(descriptor, "usage"));
    out.storage = static_cast<StorageMode>(static_cast<std::uint64_t>(ak::number_prop(descriptor, "storageMode")));
    return out;
}

Id device_new_texture(Id self, Sel, Id descriptor) {
    const perf::TraceScope zone(perf::ActiveProfileTrace(), "newTexture", "metal");
    if (descriptor == nullptr) return nullptr;
    const TextureDescriptor asked = read_descriptor(descriptor);
    auto texture = Texture::Create(state<DeviceState>(self)->device, asked);
    if (!texture) {
        std::fprintf(stderr, "  [metal] newTextureWithDescriptor: %s\n", texture.error().message.c_str());
        return nullptr;
    }
    Id out = new_texture(self, std::move(*texture));
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
    const std::shared_ptr<graphics::TextureOverrides> overrides = g_texture_overrides.load(std::memory_order_acquire);
    if (overrides != nullptr && overrides->enabled()) attach_override(self, out, *overrides, asked);
#endif
    return out;
}

// MTLResourceOptions keeps the storage mode in bits 4 to 7.
StorageMode storage_of(std::uint64_t options) { return static_cast<StorageMode>((options >> 4) & 0xF); }

Id new_buffer(Id self, std::uint64_t length, std::uint64_t options, const void* bytes) {
    const StorageMode storage = storage_of(options);
    if (bytes != nullptr && storage == StorageMode::kPrivate) return nullptr;
    auto buffer = Buffer::Create(state<DeviceState>(self)->device, length, storage);
    if (!buffer) {
        std::fprintf(stderr, "  [metal] newBufferWithLength: %s\n", buffer.error().message.c_str());
        return nullptr;
    }
    if (bytes != nullptr) std::memcpy((*buffer)->contents(), bytes, length);
    Id object = make_inline<BufferState>(g_buffer_class);
    BufferState& held = *state<BufferState>(object);
    held.device.object = objc::retain(self);
    held.buffer = std::move(*buffer);
    return object;
}
Id device_new_buffer(Id self, Sel, std::uint64_t length, std::uint64_t options) {
    perf::TraceScope zone(perf::ActiveProfileTrace(), "newBuffer", "metal");
    zone.Arg("kib", static_cast<std::int64_t>(length >> 10));
    return new_buffer(self, length, options, nullptr);
}
Id device_new_buffer_bytes(Id self, Sel, const void* bytes, std::uint64_t length, std::uint64_t options) {
    perf::TraceScope zone(perf::ActiveProfileTrace(), "newBufferWithBytes", "metal");
    zone.Arg("kib", static_cast<std::int64_t>(length >> 10));
    return bytes == nullptr ? nullptr : new_buffer(self, length, options, bytes);
}

Id device_new_queue(Id self, Sel) { return new_command_queue(self); }
Id device_new_queue_sized(Id self, Sel, std::uint64_t) { return new_command_queue(self); }

// Debug labels have nowhere to go.
void set_label(Id, Sel, Id) {}

void* buffer_contents(Id self, Sel) { return state<BufferState>(self)->buffer->contents(); }
std::uint64_t buffer_length(Id self, Sel) { return state<BufferState>(self)->buffer->length(); }
std::uint64_t buffer_storage(Id self, Sel) {
    return static_cast<std::uint64_t>(state<BufferState>(self)->buffer->storage());
}
// A managed buffer's twin takes the range at the next submission.
void buffer_did_modify(Id self, Sel, NSRange range) {
    state<BufferState>(self)->buffer->Modified(range.location, range.length);
}

const TextureDescriptor& desc(Id self) { return state<TextureState>(self)->texture->descriptor(); }
std::uint64_t texture_width(Id self, Sel) { return state<TextureState>(self)->texture->asked().width; }
std::uint64_t texture_height(Id self, Sel) { return state<TextureState>(self)->texture->asked().height; }
std::uint64_t texture_depth(Id self, Sel) { return desc(self).depth; }
std::uint64_t texture_format(Id self, Sel) { return desc(self).pixel_format; }
std::uint64_t texture_type(Id self, Sel) { return static_cast<std::uint64_t>(desc(self).type); }
std::uint64_t texture_mips(Id self, Sel) { return desc(self).mip_levels; }
std::uint64_t texture_samples(Id self, Sel) { return desc(self).sample_count; }
std::uint64_t texture_allocated(Id self, Sel) { return state<TextureState>(self)->texture->allocated(); }
std::uint64_t texture_array_length(Id self, Sel) { return desc(self).array_length; }
std::uint64_t texture_usage(Id self, Sel) { return desc(self).usage; }
std::uint64_t texture_storage(Id self, Sel) { return static_cast<std::uint64_t>(desc(self).storage); }
bool texture_framebuffer_only(Id self, Sel) { return state<TextureState>(self)->texture->is_drawable(); }

void texture_replace(Id self, Sel, Region region, std::uint64_t level, std::uint64_t slice, const void* bytes,
                     std::uint64_t bytes_per_row, std::uint64_t bytes_per_image) {
    const TextureState& held = *state<TextureState>(self);
    if (bytes == nullptr) return;
    const metal::PixelFormat& format = held.texture->format();
    const metal::TextureRegion target = region_of(slice, level, region.origin, region.size);
    const std::uint64_t tight = metal::LevelBytes(format, target.size.width, 1);
    const std::uint64_t rows = metal::LevelBytes(format, 1, target.size.height) / format.block_bytes;
    const std::uint64_t pitch = bytes_per_row == 0 ? tight : bytes_per_row;
    const std::uint64_t image = bytes_per_image == 0 ? pitch * rows : bytes_per_image;
    const std::uint64_t planes = target.size.depth;
    const auto failed = [](const std::string& why) {
        std::fprintf(stderr, "  [metal] replaceRegion: %s\n", why.c_str());
    };
    if (tight == 0 || rows == 0 || planes == 0 || pitch < tight || image < pitch * rows) {
        return failed("the region or its row pitch is not valid");
    }
    auto staging = Buffer::CreateStaging(device_of(held.device.object), tight * rows * planes);
    if (!staging) return failed(staging.error().message);
    // Row by row: the caller's last row need not be a whole pitch long.
    auto* out = static_cast<std::uint8_t*>((*staging)->contents());
    const auto* in = static_cast<const std::uint8_t*>(bytes);
    for (std::uint64_t plane = 0; plane < planes; ++plane) {
        for (std::uint64_t row = 0; row < rows; ++row, out += tight)
            std::memcpy(out, in + plane * image + row * pitch, tight);
    }
    const std::shared_ptr<Buffer> source = std::move(*staging);
    const Result<void> done = run_now(held.device.object, [&](metal::CommandBuffer& commands) {
        return commands.CopyBufferToTexture(source, 0, 0, held.texture, target);
    });
    if (!done) return failed(done.error().message);
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
    if (held.session != nullptr && slice == 0 && region.origin.z == 0 && planes == 1 &&
        held.session->IsWholeLevelZero(level, region.origin.x, region.origin.y, region.size.x, region.size.y)) {
        held.session->LevelZeroUploaded({source, static_cast<const std::uint8_t*>(source->contents()), tight});
    }
#endif
}
void texture_replace_level(Id self, Sel, Region region, std::uint64_t level, const void* bytes,
                           std::uint64_t bytes_per_row) {
    texture_replace(self, nullptr, region, level, 0, bytes, bytes_per_row, 0);
}

Id descriptor_init(Id self, Sel) {
    const TextureDescriptor defaults;
    ak::set_number_prop(self, "textureType", static_cast<double>(defaults.type));
    ak::set_number_prop(self, "width", defaults.width);
    ak::set_number_prop(self, "height", defaults.height);
    ak::set_number_prop(self, "depth", defaults.depth);
    ak::set_number_prop(self, "mipmapLevelCount", defaults.mip_levels);
    ak::set_number_prop(self, "sampleCount", defaults.sample_count);
    ak::set_number_prop(self, "arrayLength", defaults.array_length);
    ak::set_number_prop(self, "usage", static_cast<double>(defaults.usage));
    ak::set_number_prop(self, "storageMode", static_cast<double>(defaults.storage));
    return self;
}

std::uint32_t full_mip_count(std::uint64_t width, std::uint64_t height) {
    std::uint32_t levels = 1;
    for (std::uint64_t size = std::max(width, height); size > 1; size >>= 1) ++levels;
    return levels;
}

Id descriptor_of(Class cls, TextureType type, std::uint64_t format, std::uint64_t width, std::uint64_t height,
                 bool mipmapped) {
    Id descriptor = keep(msg(msg(as_id(cls), "alloc"), "init"));
    ak::set_number_prop(descriptor, "textureType", static_cast<double>(type));
    ak::set_number_prop(descriptor, "pixelFormat", static_cast<double>(format));
    ak::set_number_prop(descriptor, "width", static_cast<double>(width));
    ak::set_number_prop(descriptor, "height", static_cast<double>(height));
    if (mipmapped) ak::set_number_prop(descriptor, "mipmapLevelCount", full_mip_count(width, height));
    return descriptor;
}
Id descriptor_2d(Id cls, Sel, std::uint64_t format, std::uint64_t width, std::uint64_t height, bool mipmapped) {
    return descriptor_of(as_class(cls), TextureType::k2D, format, width, height, mipmapped);
}
Id descriptor_cube(Id cls, Sel, std::uint64_t format, std::uint64_t size, bool mipmapped) {
    return descriptor_of(as_class(cls), TextureType::kCube, format, size, size, mipmapped);
}

Id capture_manager(Id cls, Sel) {
    static Id shared = msg(msg(cls, "alloc"), "init");
    return shared;
}

void define_classes() {
    Builder device = object_class("NightcapMTLDevice", &dealloc<DeviceState>);
    device.method("name", device_name)
        .method("supportsFeatureSet:", device_supports_feature_set)
        .method("supportsFamily:", device_supports_family)
        .method("supportsTextureSampleCount:", device_supports_sample_count)
        .method("isDepth24Stencil8PixelFormatSupported", device_depth24)
        .method("isLowPower", device_low_power)
        .method("hasUnifiedMemory", device_unified)
        .method("isHeadless", device_no)
        .method("isRemovable", device_no)
        .method("maxBufferLength", device_max_buffer)
        .method("recommendedMaxWorkingSetSize", device_working_set)
        .method("currentAllocatedSize", device_allocated)
        .method("argumentBuffersSupport", device_argument_buffers)
        .method("newTextureWithDescriptor:", device_new_texture)
        .method("newBufferWithLength:options:", device_new_buffer)
        .method("newBufferWithBytes:length:options:", device_new_buffer_bytes)
        .method("newCommandQueue", device_new_queue)
        .method("newCommandQueueWithMaxCommandBufferCount:", device_new_queue_sized);
    add_library_methods(device);
    add_pipeline_methods(device);
    g_device_class = device.finish();

    Builder buffer = object_class("NightcapMTLBuffer", &dealloc_inline<BufferState>);
    buffer.method("device", device_getter<BufferState>)
        .method("contents", buffer_contents)
        .method("length", buffer_length)
        .method("storageMode", buffer_storage)
        .method("didModifyRange:", buffer_did_modify);
    g_buffer_class = buffer.finish();

    Builder texture = object_class("NightcapMTLTexture", &dealloc_inline<TextureState>);
    texture.method("device", device_getter<TextureState>)
        .method("width", texture_width)
        .method("height", texture_height)
        .method("depth", texture_depth)
        .method("pixelFormat", texture_format)
        .method("textureType", texture_type)
        .method("mipmapLevelCount", texture_mips)
        .method("sampleCount", texture_samples)
        .method("allocatedSize", texture_allocated)
        .method("arrayLength", texture_array_length)
        .method("usage", texture_usage)
        .method("storageMode", texture_storage)
        .method("isFramebufferOnly", texture_framebuffer_only)
        .method("replaceRegion:mipmapLevel:slice:withBytes:bytesPerRow:bytesPerImage:", texture_replace)
        .method("replaceRegion:mipmapLevel:withBytes:bytesPerRow:", texture_replace_level);
    g_texture_class = texture.finish();

    Builder descriptor = descriptor_class("MTLTextureDescriptor");
    descriptor.method("init", descriptor_init)
        .cmethod("texture2DDescriptorWithPixelFormat:width:height:mipmapped:", descriptor_2d)
        .cmethod("textureCubeDescriptorWithPixelFormat:size:mipmapped:", descriptor_cube);
    ak::define_props(descriptor, {{"textureType", 'i'},
                                  {"pixelFormat", 'i'},
                                  {"width", 'i'},
                                  {"height", 'i'},
                                  {"depth", 'i'},
                                  {"mipmapLevelCount", 'i'},
                                  {"sampleCount", 'i'},
                                  {"arrayLength", 'i'},
                                  {"usage", 'i'},
                                  {"storageMode", 'i'},
                                  {"cpuCacheMode", 'i'},
                                  {"resourceOptions", 'i'}});
    descriptor.finish();

    // The client asks the capture manager only whether a capture is running;
    // an object that answers no to everything says it is not.
    Builder capture = descriptor_class("MTLCaptureManager");
    capture.cmethod("sharedCaptureManager", capture_manager);
    capture.finish();

    define_command_classes();
    define_layer_classes();
    define_shader_classes();
    define_pipeline_classes();
}

}  // namespace

// The classes client code names, which the Metal library has to export.
std::vector<std::string>& public_classes() {
    static std::vector<std::string> names;
    return names;
}

Builder descriptor_class(const char* name) { return descriptor_class(name, ak::ak_dealloc); }

Builder descriptor_class(const char* name, void (*destroy)(Id, Sel)) {
    public_classes().emplace_back(name);
    Builder builder(name, &objc::g_nsobject_class);
    builder.ivar("_impl").method("dealloc", destroy);
    add_missing_fallback(builder);
    return builder;
}

Builder object_class(const char* name, void (*destroy)(Id, Sel)) {
    Builder builder(name, &objc::g_nsobject_class);
    builder.ivar("_impl").method("dealloc", destroy).method("setLabel:", set_label);
    add_missing_fallback(builder);
    return builder;
}

std::uint32_t clamp32(std::uint64_t value) {
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(value, 0xFFFFFFFFU));
}

metal::TextureRegion region_of(std::uint64_t slice, std::uint64_t level, Triple origin, Triple size) {
    const auto at = [](std::uint64_t v) { return static_cast<std::int32_t>(std::min<std::uint64_t>(v, 0x7FFFFFFF)); };
    return {
        clamp32(level),
        clamp32(slice),
        {at(origin.x), at(origin.y), at(origin.z)},
        {clamp32(size.x), clamp32(size.y), clamp32(size.z)}};
}

std::atomic<Id> g_made_device{nullptr};
std::atomic<bool> g_device_failed{false};
std::mutex g_device_creating;

void forget_device_failure_for_testing() {
    const std::lock_guard guard(g_device_creating);
    g_device_failed.store(false, std::memory_order_release);
}

Id shared_device() {
    if (!metal_offered()) return nullptr;
    if (Id made = g_made_device.load(std::memory_order_acquire)) return made;
    if (g_device_failed.load(std::memory_order_acquire)) return nullptr;
    const std::lock_guard guard(g_device_creating);
    if (Id made = g_made_device.load(std::memory_order_acquire)) return made;
    if (g_device_failed.load(std::memory_order_acquire)) return nullptr;
    auto created = Device::Create();
    if (!created) {
        std::fprintf(stderr, "  [metal] no device: %s\n", created.error().message.c_str());
        g_device_failed.store(true, std::memory_order_release);
        // The client falls back to OpenGL, which only stretches a scaled world.
        metal::StopSceneUpscaling("no Metal device");
        return nullptr;
    }
    DeviceState* held = new DeviceState;
    held->device = std::move(*created);
    Id made = make(g_device_class, held);
    g_made_device.store(made, std::memory_order_release);
    return made;
}

Id made_shared_device() { return g_made_device.load(std::memory_order_acquire); }

std::shared_ptr<Device> device_of(Id device) {
    return is_kind(device, g_device_class) ? state<DeviceState>(device)->device : nullptr;
}
std::shared_ptr<Texture> texture_of(Id texture) {
    if (!is_kind(texture, g_texture_class)) return nullptr;
    const TextureState& held = *state<TextureState>(texture);
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
    if (held.shown != nullptr) {
        held.session->ResolveBeforeUse();
        if (std::shared_ptr<Texture> shown = held.shown->get()) return shown;
    }
#endif
    return held.texture;
}

const std::shared_ptr<Texture>* plain_texture_of(Id texture) {
    static const std::shared_ptr<Texture> kNone;
    if (!is_kind(texture, g_texture_class)) return &kNone;
    const TextureState& held = *state<TextureState>(texture);
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
    if (held.shown != nullptr) return nullptr;
#endif
    return &held.texture;
}

void texture_overrides_new_frame() {
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
    if (const std::shared_ptr<graphics::TextureOverrides> overrides =
            g_texture_overrides.load(std::memory_order_acquire)) {
        overrides->NewFrame();
    }
#endif
}
std::shared_ptr<Texture> game_texture_of(Id texture) {
    return is_kind(texture, g_texture_class) ? state<TextureState>(texture)->texture : nullptr;
}
const std::shared_ptr<Buffer>& buffer_of(Id buffer) {
    static const std::shared_ptr<Buffer> kNone;
    return is_kind(buffer, g_buffer_class) ? state<BufferState>(buffer)->buffer : kNone;
}

Id new_texture(Id device, std::shared_ptr<Texture> texture) {
    Id object = make_inline<TextureState>(g_texture_class);
    TextureState* held = state<TextureState>(object);
    held->device.object = objc::retain(device);
    held->texture = std::move(texture);
    return object;
}

void note_blit_upload(Id texture, std::uint64_t slice, std::uint64_t level, Triple origin, Triple size,
                      const std::shared_ptr<Buffer>& source, std::uint64_t offset, std::uint64_t bytes_per_row,
                      metal::CommandBuffer& commands) {
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
    if (source == nullptr || !is_kind(texture, g_texture_class)) return;
    const TextureState& held = *state<TextureState>(texture);
    if (held.session == nullptr || slice != 0 || origin.z != 0 || size.z != 1 ||
        !held.session->IsWholeLevelZero(level, origin.x, origin.y, size.x, size.y)) {
        return;
    }
    const std::uint64_t tight = held.session->tight_row_bytes();
    const std::uint64_t pitch = bytes_per_row == 0 ? tight : bytes_per_row;
    const std::uint64_t length = pitch * (held.session->rows() - 1) + tight;
    if (pitch < tight || offset > source->length() || length > source->length() - offset) return;
    auto copy = Buffer::Create(device_of(held.device.object), length, StorageMode::kShared);
    if (!copy) {
        std::fprintf(stderr, "  [texture] upload snapshot: %s\n", copy.error().message.c_str());
        return;
    }
    const std::shared_ptr<Buffer> snapshot = std::move(*copy);
    if (!commands.CopyBufferToBuffer(source, offset, snapshot, 0, length)) return;
    commands.OnCompleted([session = std::weak_ptr(held.session), snapshot, pitch] {
        if (const std::shared_ptr<graphics::TextureOverrideSession> live = session.lock()) {
            live->LevelZeroUploaded({snapshot, static_cast<const std::uint8_t*>(snapshot->contents()), pitch});
        }
    });
#else
    (void)texture, (void)slice, (void)level, (void)origin, (void)size, (void)source, (void)offset, (void)bytes_per_row,
        (void)commands;
#endif
}

Result<void> run_now(Id device, const std::function<Result<void>(metal::CommandBuffer&)>& encode) {
    DeviceState& held = *state<DeviceState>(device);
    std::shared_ptr<metal::CommandQueue> queue;
    {
        const std::lock_guard guard(held.lock);
        if (held.utility_queue == nullptr) {
            NIGHTCAP_TRY(made, metal::CommandQueue::Create(held.device, encodes_on_worker()));
            held.utility_queue = std::move(made);
        }
        queue = held.utility_queue;
    }
    NIGHTCAP_TRY(commands, queue->MakeCommandBuffer());
    NIGHTCAP_TRY_VOID(encode(*commands));
    return commands->Commit();
}
#else
void texture_overrides_new_frame() {}
fnd::Id shared_device() { return nullptr; }
fnd::Id made_shared_device() { return nullptr; }
void add_layer_methods(fnd::Builder&) {}
void close_layers(int) {}
void forget_layers(int) {}
void settle_frames() {}
void expose_window(int) {}
std::vector<fnd::Id> layers_over_window() { return {}; }
void sync_layers() {}
bool cut_windows() { return false; }
graphics::PaintResult present_window_pixels(int, const std::uint32_t*, int, int, std::size_t, const graphics::Damage&,
                                            bool) {
    return graphics::PaintResult::kFailed;
}
void present_view_pixels(fnd::Id, int, const std::uint32_t*, int, int, std::size_t, const graphics::Damage&, bool) {}
void drop_view_pixels(fnd::Id) {}
#endif

}  // namespace mtl

void set_texture_overrides(std::shared_ptr<graphics::TextureOverrides> overrides) {
#if NIGHTCAP_HAVE_METAL && NIGHTCAP_HAVE_TEXTURE_OVERRIDES
    set_gl_texture_overrides(overrides);
    mtl::g_texture_overrides.store(std::move(overrides), std::memory_order_release);
#else
    (void)overrides;
#endif
}

std::shared_ptr<metal::Texture> metal_texture_of(void* texture) {
#if NIGHTCAP_HAVE_METAL
    return texture != nullptr ? mtl::game_texture_of(static_cast<fnd::Id>(texture)) : nullptr;
#else
    (void)texture;
    return nullptr;
#endif
}

bool metal_on_commit(void* command_buffer, std::shared_ptr<const metal::CommitHook> hook) {
#if NIGHTCAP_HAVE_METAL
    return command_buffer != nullptr && mtl::on_commit(static_cast<fnd::Id>(command_buffer), std::move(hook));
#else
    (void)command_buffer;
    (void)hook;
    return false;
#endif
}

std::shared_ptr<metal::Texture> metal_mirror_target(void* command_buffer) {
#if NIGHTCAP_HAVE_METAL
    return command_buffer != nullptr ? mtl::mirror_target(static_cast<fnd::Id>(command_buffer)) : nullptr;
#else
    (void)command_buffer;
    return nullptr;
#endif
}

namespace {

// "Create" and "Copy": the caller owns what these return.
fnd::Id default_device() { return objc::retain(mtl::shared_device()); }
fnd::Id copy_all_devices() {
    fnd::Id device = mtl::shared_device();
    return device != nullptr ? fnd::new_array({device}) : fnd::new_array({});
}

}  // namespace

loader::HostLibrary make_metal() {
    ensure_foundation_defined();
    loader::HostLibrary library{std::string(kMetalInstallName)};
#if NIGHTCAP_HAVE_METAL
    static std::once_flag once;
    std::call_once(once, mtl::define_classes);
    for (const std::string& name : mtl::public_classes()) {
        objc::Class cls = objc::class_named(name.c_str());
        define(library, "_OBJC_CLASS_$_" + name, cls);
        define(library, "_OBJC_METACLASS_$_" + name, cls->isa);
    }
#endif
    define(library, "_MTLCreateSystemDefaultDevice", &default_device);
    define(library, "_MTLCopyAllDevices", &copy_all_devices);
    return library;
}

}  // namespace nightcap::darwin
