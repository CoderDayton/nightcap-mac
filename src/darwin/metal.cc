// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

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
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

#include "appkit/ak.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/texture_overrides.h"
#include "registry.h"

#if NIGHTCAP_HAVE_METAL
#include "nightcap/metal/command.h"
#include "nightcap/metal/resources.h"
#endif
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
#include "nightcap/graphics/chrome_trace_writer.h"
#include "nightcap/graphics/texture_override.h"
#endif

namespace nightcap::darwin {

void ensure_foundation_defined();

bool metal_offered() {
#if NIGHTCAP_HAVE_METAL
  const char* value = std::getenv("NIGHTCAP_METAL");
  return value == nullptr || std::string_view(value) != "0";
#else
  return false;
#endif
}

namespace mtl {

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
struct TextureState {
  Retained device;
  std::shared_ptr<Texture> texture;
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
  std::optional<TextureDescriptor> reported;
  std::shared_ptr<graphics::TextureOverrides> overrides;
  std::unique_ptr<graphics::OverrideTexture> override;
#endif
};

#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
std::atomic<std::shared_ptr<graphics::TextureOverrides>> g_texture_overrides;

std::optional<graphics::TexelLayout> override_layout(std::uint64_t pixel_format) {
  switch (pixel_format) {
    case 70:
    case 71:
      return graphics::TexelLayout::kRgba8;
    case 80:
    case 81:
      return graphics::TexelLayout::kBgra8;
    case 130:
    case 131:
      return graphics::TexelLayout::kBc1;
    case 132:
    case 133:
      return graphics::TexelLayout::kBc2;
    case 134:
    case 135:
      return graphics::TexelLayout::kBc3;
    default:
      return std::nullopt;
  }
}

std::unique_ptr<graphics::OverrideTexture> override_for(const graphics::TextureOverrides& overrides,
                                                        const TextureDescriptor& asked) {
  const std::optional<graphics::TexelLayout> layout = override_layout(asked.pixel_format);
  constexpr std::uint64_t kWritten = metal::kTextureUsageShaderWrite | metal::kTextureUsageRenderTarget;
  if (!layout || asked.type != TextureType::k2D || asked.depth != 1 || asked.array_length != 1 ||
      asked.sample_count != 1 || (asked.usage & kWritten) != 0 || !overrides.MayReplace(asked.width, asked.height)) {
    return nullptr;
  }
  auto out = std::make_unique<graphics::OverrideTexture>();
  out->layout = *layout;
  out->width = asked.width;
  out->height = asked.height;
  return out;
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
  const graphics::TraceScope zone(graphics::ActiveProfileTrace(), "newTexture", "metal");
  if (descriptor == nullptr) return nullptr;
  const TextureDescriptor asked = read_descriptor(descriptor);
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
  std::shared_ptr<graphics::TextureOverrides> overrides = g_texture_overrides.load(std::memory_order_acquire);
  std::unique_ptr<graphics::OverrideTexture> override =
      overrides != nullptr && overrides->enabled() ? override_for(*overrides, asked) : nullptr;
#endif
  auto texture = Texture::Create(state<DeviceState>(self)->device, asked);
  if (!texture) {
    std::fprintf(stderr, "  [metal] newTextureWithDescriptor: %s\n", texture.error().message.c_str());
    return nullptr;
  }
  Id out = new_texture(self, std::move(*texture));
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
  if (override != nullptr) {
    TextureState& held = *state<TextureState>(out);
    held.reported = asked;
    held.overrides = std::move(overrides);
    held.override = std::move(override);
  }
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
  return make(g_buffer_class, new BufferState{{objc::retain(self)}, std::move(*buffer)});
}
Id device_new_buffer(Id self, Sel, std::uint64_t length, std::uint64_t options) {
  graphics::TraceScope zone(graphics::ActiveProfileTrace(), "newBuffer", "metal");
  zone.Arg("kib", static_cast<std::int64_t>(length >> 10));
  return new_buffer(self, length, options, nullptr);
}
Id device_new_buffer_bytes(Id self, Sel, const void* bytes, std::uint64_t length, std::uint64_t options) {
  graphics::TraceScope zone(graphics::ActiveProfileTrace(), "newBufferWithBytes", "metal");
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
// contents() is the buffer's own memory, so there is nothing to copy.
void buffer_did_modify(Id, Sel, NSRange) {}

const TextureDescriptor& desc(Id self) {
  const TextureState& held = *state<TextureState>(self);
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
  if (held.reported) return *held.reported;
#endif
  return held.texture->descriptor();
}
std::uint64_t texture_width(Id self, Sel) { return desc(self).width; }
std::uint64_t texture_height(Id self, Sel) { return desc(self).height; }
std::uint64_t texture_depth(Id self, Sel) { return desc(self).depth; }
std::uint64_t texture_format(Id self, Sel) { return desc(self).pixel_format; }
std::uint64_t texture_type(Id self, Sel) { return static_cast<std::uint64_t>(desc(self).type); }
std::uint64_t texture_mips(Id self, Sel) { return desc(self).mip_levels; }
std::uint64_t texture_samples(Id self, Sel) { return desc(self).sample_count; }
std::uint64_t texture_array_length(Id self, Sel) { return desc(self).array_length; }
std::uint64_t texture_usage(Id self, Sel) { return desc(self).usage; }
std::uint64_t texture_storage(Id self, Sel) { return static_cast<std::uint64_t>(desc(self).storage); }
bool texture_framebuffer_only(Id self, Sel) { return state<TextureState>(self)->texture->is_drawable(); }

void texture_replace(Id self, Sel, Region region, std::uint64_t level, std::uint64_t slice, const void* bytes,
                     std::uint64_t bytes_per_row, std::uint64_t bytes_per_image) {
  const TextureState& held = *state<TextureState>(self);
  if (bytes == nullptr) return;
  std::shared_ptr<Buffer> staged;
  metal::TextureRegion staged_region;
  switch (override_upload(self, level, region.origin, region.size, bytes, SIZE_MAX, bytes_per_row, &staged,
                          &staged_region)) {
    case OverrideUpload::kStaged: {
      const Result<void> done = run_now(held.device.object, [&](metal::CommandBuffer& commands) {
        return commands.CopyBufferToTexture(staged, 0, 0, held.texture, staged_region);
      });
      if (!done) std::fprintf(stderr, "  [metal] replaceRegion: %s\n", done.error().message.c_str());
      return;
    }
    case OverrideUpload::kDropped:
      return;
    case OverrideUpload::kAsIs:
      break;
  }
  const metal::PixelFormat& format = held.texture->format();
  const metal::TextureRegion target = region_of(slice, level, region.origin, region.size);
  const std::uint64_t tight = metal::LevelBytes(format, target.size.width, 1);
  const std::uint64_t rows = metal::LevelBytes(format, 1, target.size.height) / format.block_bytes;
  const std::uint64_t pitch = bytes_per_row == 0 ? tight : bytes_per_row;
  const std::uint64_t image = bytes_per_image == 0 ? pitch * rows : bytes_per_image;
  const std::uint64_t planes = target.size.depth;
  const auto failed = [](const std::string& why) { std::fprintf(stderr, "  [metal] replaceRegion: %s\n", why.c_str()); };
  if (tight == 0 || rows == 0 || planes == 0 || pitch < tight || image < pitch * rows) {
    return failed("the region or its row pitch is not valid");
  }
  auto staging = Buffer::Create(device_of(held.device.object), tight * rows * planes, StorageMode::kShared);
  if (!staging) return failed(staging.error().message);
  // Row by row: the caller's last row need not be a whole pitch long.
  auto* out = static_cast<std::uint8_t*>((*staging)->contents());
  const auto* in = static_cast<const std::uint8_t*>(bytes);
  for (std::uint64_t plane = 0; plane < planes; ++plane) {
    for (std::uint64_t row = 0; row < rows; ++row, out += tight) std::memcpy(out, in + plane * image + row * pitch, tight);
  }
  const std::shared_ptr<Buffer> source = std::move(*staging);
  const Result<void> done = run_now(held.device.object, [&](metal::CommandBuffer& commands) {
    return commands.CopyBufferToTexture(source, 0, 0, held.texture, target);
  });
  if (!done) failed(done.error().message);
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

  Builder buffer = object_class("NightcapMTLBuffer", &dealloc<BufferState>);
  buffer.method("device", device_getter<BufferState>)
      .method("contents", buffer_contents)
      .method("length", buffer_length)
      .method("storageMode", buffer_storage)
      .method("didModifyRange:", buffer_did_modify);
  g_buffer_class = buffer.finish();

  Builder texture = object_class("NightcapMTLTexture", &dealloc<TextureState>);
  texture.method("device", device_getter<TextureState>)
      .method("width", texture_width)
      .method("height", texture_height)
      .method("depth", texture_depth)
      .method("pixelFormat", texture_format)
      .method("textureType", texture_type)
      .method("mipmapLevelCount", texture_mips)
      .method("sampleCount", texture_samples)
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
  ak::define_props(descriptor, {{"textureType", 'i'}, {"pixelFormat", 'i'}, {"width", 'i'}, {"height", 'i'},
                                {"depth", 'i'}, {"mipmapLevelCount", 'i'}, {"sampleCount", 'i'},
                                {"arrayLength", 'i'}, {"usage", 'i'}, {"storageMode", 'i'},
                                {"cpuCacheMode", 'i'}, {"resourceOptions", 'i'}});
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

Builder descriptor_class(const char* name) {
  public_classes().emplace_back(name);
  Builder builder(name, &objc::g_nsobject_class);
  builder.ivar("_impl").method("dealloc", ak::ak_dealloc);
  add_missing_fallback(builder);
  return builder;
}

Builder object_class(const char* name, void (*destroy)(Id, Sel)) {
  Builder builder(name, &objc::g_nsobject_class);
  builder.ivar("_impl").method("dealloc", destroy).method("setLabel:", set_label);
  add_missing_fallback(builder);
  return builder;
}

std::uint32_t clamp32(std::uint64_t value) { return static_cast<std::uint32_t>(std::min<std::uint64_t>(value, 0xFFFFFFFFU)); }

metal::TextureRegion region_of(std::uint64_t slice, std::uint64_t level, Triple origin, Triple size) {
  const auto at = [](std::uint64_t v) { return static_cast<std::int32_t>(std::min<std::uint64_t>(v, 0x7FFFFFFF)); };
  return {clamp32(level), clamp32(slice), {at(origin.x), at(origin.y), at(origin.z)},
          {clamp32(size.x), clamp32(size.y), clamp32(size.z)}};
}

std::atomic<Id> g_made_device{nullptr};

Id shared_device() {
  static Id device = [] {
    Id made = nullptr;
    if (!metal_offered()) return made;
    auto created = Device::Create();
    if (!created) {
      std::fprintf(stderr, "  [metal] no device: %s\n", created.error().message.c_str());
      return made;
    }
    DeviceState* held = new DeviceState;
    held->device = std::move(*created);
    made = make(g_device_class, held);
    g_made_device.store(made, std::memory_order_release);
    return made;
  }();
  return device;
}

Id made_shared_device() { return g_made_device.load(std::memory_order_acquire); }

std::shared_ptr<Device> device_of(Id device) {
  return is_kind(device, g_device_class) ? state<DeviceState>(device)->device : nullptr;
}
std::shared_ptr<Texture> texture_of(Id texture) {
  return is_kind(texture, g_texture_class) ? state<TextureState>(texture)->texture : nullptr;
}
std::shared_ptr<Buffer> buffer_of(Id buffer) {
  return is_kind(buffer, g_buffer_class) ? state<BufferState>(buffer)->buffer : nullptr;
}

#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
void convert_for_override(TextureState& held) {
  graphics::OverrideTexture& override = *held.override;
  {
    const std::lock_guard guard(override.lock);
    if (override.converted) return;
  }
  if (held.texture->layout() != VK_IMAGE_LAYOUT_UNDEFINED) {
    std::fprintf(stderr, "  [texture] override skipped: the %ux%u texture was drawn before its upload\n",
                 override.width, override.height);
    return;
  }
  TextureDescriptor made = *held.reported;
  const std::uint32_t scale = held.overrides->UpscaleFor(override.width, override.height);
  made.width = override.width * scale;
  made.height = override.height * scale;
  if (graphics::IsBlockCompressed(override.layout)) made.pixel_format = made.pixel_format % 2 == 1 ? 71 : 70;
  auto texture = Texture::Create(device_of(held.device.object), made);
  if (!texture) {
    std::fprintf(stderr, "  [texture] override skipped: %s\n", texture.error().message.c_str());
    return;
  }
  held.texture = std::move(*texture);
  const std::lock_guard guard(override.lock);
  override.scale = scale;
  override.converted = true;
}
#endif

Id new_texture(Id device, std::shared_ptr<Texture> texture) {
  auto* held = new TextureState;
  held->device.object = objc::retain(device);
  held->texture = std::move(texture);
  return make(g_texture_class, held);
}

OverrideUpload override_upload(Id texture, std::uint64_t level, Triple origin, Triple size, const void* bytes,
                               std::size_t available, std::uint64_t bytes_per_row, std::shared_ptr<Buffer>* staged,
                               metal::TextureRegion* target) {
  const graphics::TraceScope zone(graphics::ActiveProfileTrace(), "texture override check", "metal");
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
  if (!is_kind(texture, g_texture_class)) return OverrideUpload::kAsIs;
  TextureState& held = *state<TextureState>(texture);
  if (held.override == nullptr) return OverrideUpload::kAsIs;
  graphics::OverrideTexture& override = *held.override;
  const auto unprepared = [&] {
    const std::lock_guard guard(override.lock);
    const bool stored_otherwise = override.converted && (graphics::IsBlockCompressed(override.layout) || override.scale > 1);
    return stored_otherwise ? OverrideUpload::kDropped : OverrideUpload::kAsIs;
  };
  constexpr std::uint64_t kMax = 0xFFFFFFFFU;
  if (bytes == nullptr || origin.z != 0 || size.z != 1 || level > 31 || origin.x > kMax || origin.y > kMax ||
      size.x == 0 || size.y == 0 || size.x > kMax || size.y > kMax) {
    return unprepared();
  }
  const graphics::LevelRegion region{static_cast<std::uint32_t>(level), static_cast<std::uint32_t>(origin.x),
                                     static_cast<std::uint32_t>(origin.y), static_cast<std::uint32_t>(size.x),
                                     static_cast<std::uint32_t>(size.y)};
  const std::size_t tight = graphics::RowBytes(override.layout, region.width);
  const std::size_t pitch = bytes_per_row == 0 ? tight : bytes_per_row;
  const std::uint32_t rows = graphics::Rows(override.layout, region.height);
  if (pitch < tight || (available != SIZE_MAX && pitch * (rows - 1) + tight > available)) return unprepared();
  const auto* texels_in = static_cast<const std::uint8_t*>(bytes);
  if (graphics::IsWholeLevelZero(override, region) &&
      graphics::MatchLevelZero(*held.overrides, override, texels_in, pitch) != nullptr) {
    convert_for_override(held);
  }
  std::vector<std::uint8_t> texels;
  if (!graphics::PrepareUpload(override, region, texels_in, pitch, &texels)) return unprepared();
  auto buffer = Buffer::Create(device_of(held.device.object), texels.size(), StorageMode::kShared);
  if (!buffer) {
    std::fprintf(stderr, "  [texture] upload: %s\n", buffer.error().message.c_str());
    return OverrideUpload::kDropped;
  }
  std::memcpy((*buffer)->contents(), texels.data(), texels.size());
  *staged = std::move(*buffer);
  const std::uint64_t scale = override.scale;
  *target = region_of(0, level, {origin.x * scale, origin.y * scale, 0}, {size.x * scale, size.y * scale, 1});
  return OverrideUpload::kStaged;
#else
  (void)texture, (void)level, (void)origin, (void)size, (void)bytes, (void)available, (void)bytes_per_row,
      (void)staged, (void)target;
  return OverrideUpload::kAsIs;
#endif
}

Result<void> run_now(Id device, const std::function<Result<void>(metal::CommandBuffer&)>& encode, bool wait) {
  DeviceState& held = *state<DeviceState>(device);
  std::shared_ptr<metal::CommandQueue> queue;
  {
    const std::lock_guard guard(held.lock);
    if (held.utility_queue == nullptr) {
      NIGHTCAP_TRY(made, metal::CommandQueue::Create(held.device));
      held.utility_queue = std::move(made);
    }
    queue = held.utility_queue;
  }
  NIGHTCAP_TRY(commands, queue->MakeCommandBuffer());
  NIGHTCAP_TRY_VOID(encode(*commands));
  NIGHTCAP_TRY_VOID(commands->Commit());
  if (!wait) return {};
  commands->WaitUntilCompleted();
  if (commands->status() != metal::CommandStatus::kCompleted) return fail("the GPU did not finish the commands");
  return {};
}
#else
fnd::Id shared_device() { return nullptr; }
fnd::Id made_shared_device() { return nullptr; }
void add_layer_methods(fnd::Builder&) {}
void close_layers(int) {}
#endif

}  // namespace mtl

void set_texture_overrides(std::shared_ptr<graphics::TextureOverrides> overrides) {
#if NIGHTCAP_HAVE_METAL && NIGHTCAP_HAVE_TEXTURE_OVERRIDES
  mtl::g_texture_overrides.store(std::move(overrides), std::memory_order_release);
#else
  (void)overrides;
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
