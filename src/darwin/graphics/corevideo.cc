// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>

#include "media/media_types.h"
#include "nightcap/darwin/media.h"
#include "registry.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using fnd::Id;
using media::PixelBuffer;
using media::Plane;

constexpr std::int32_t kSuccess = 0, kError = -6660, kInvalidArgument = -6661, kAllocationFailed = -6662,
                       kInvalidPixelFormat = -6680;
constexpr std::size_t kAlign = 64;

fnd::Class g_buffer_class, g_pool_class;
Id g_key_format, g_key_width, g_key_height, g_key_iosurface, g_key_metal, g_key_cgimage, g_key_cgbitmap;

struct Pool {
    std::uint32_t format;
    std::size_t width, height;
};

std::size_t aligned(std::size_t bytes) { return (bytes + kAlign - 1) / kAlign * kAlign; }

bool is_biplanar(std::uint32_t format) { return format == media::kPixelNv12Video || format == media::kPixelNv12Full; }
bool is_triplanar(std::uint32_t format) { return format == media::kPixelI420 || format == media::kPixelI420Full; }
bool is_packed(std::uint32_t format) {
    return format == media::kPixelBgra || format == media::kPixelRgba || format == media::kPixelArgb;
}

void buffer_dealloc(Id self, objc::Sel) {
    if (auto* state = fnd::state<PixelBuffer>(self)) {
        std::free(state->memory);
        if (state->attachments != nullptr) objc::release(state->attachments);
        delete state;
    }
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

void pool_dealloc(Id self, objc::Sel) {
    delete fnd::state<Pool>(self);
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

void define_classes() {
    static std::once_flag once;
    std::call_once(once, [] {
        ensure_foundation_defined();
        g_buffer_class = fnd::Builder("CVPixelBuffer", &objc::g_nsobject_class)
                             .ivar("_impl")
                             .method("dealloc", buffer_dealloc)
                             .finish();
        g_pool_class = fnd::Builder("CVPixelBufferPool", &objc::g_nsobject_class)
                           .ivar("_impl")
                           .method("dealloc", pool_dealloc)
                           .finish();
        g_key_format = fnd::constant_string("PixelFormatType");
        g_key_width = fnd::constant_string("Width");
        g_key_height = fnd::constant_string("Height");
        g_key_iosurface = fnd::constant_string("IOSurfaceProperties");
        g_key_metal = fnd::constant_string("MetalCompatibility");
        g_key_cgimage = fnd::constant_string("CGImageCompatibility");
        g_key_cgbitmap = fnd::constant_string("CGBitmapContextCompatibility");
    });
}

}  // namespace

namespace media {

bool pixel_format_known(std::uint32_t format) {
    return is_biplanar(format) || is_triplanar(format) || is_packed(format);
}

PixelBuffer* pixel_buffer(Id object) {
    define_classes();
    return fnd::is_kind(object, g_buffer_class) ? fnd::state<PixelBuffer>(object) : nullptr;
}

Id pixel_buffer_new(std::uint32_t format, std::size_t width, std::size_t height) {
    define_classes();
    if (!pixel_format_known(format) || width == 0 || height == 0 || width > 16384 || height > 16384) return nullptr;
    auto state = std::make_unique<PixelBuffer>();
    state->format = format;
    state->width = width;
    state->height = height;
    const std::size_t half_w = (width + 1) / 2, half_h = (height + 1) / 2;
    if (is_packed(format)) {
        state->planes = {{nullptr, width, height, aligned(width * 4)}};
    } else if (is_biplanar(format)) {
        state->planes = {{nullptr, width, height, aligned(width)}, {nullptr, half_w, half_h, aligned(half_w * 2)}};
    } else {
        state->planes = {
            {nullptr, width, height, aligned(width)},
            {nullptr, half_w, half_h, aligned(half_w)},
            {nullptr, half_w, half_h, aligned(half_w)}};
    }
    for (const Plane& plane : state->planes) state->size += plane.stride * plane.height;
    state->memory = static_cast<std::uint8_t*>(std::aligned_alloc(kAlign, aligned(state->size)));
    if (state->memory == nullptr) return nullptr;
    std::memset(state->memory, 0, state->size);
    std::size_t offset = 0;
    for (Plane& plane : state->planes) {
        plane.data = state->memory + offset;
        offset += plane.stride * plane.height;
    }
    Id object = fnd::make_instance(g_buffer_class);
    fnd::state_slot(object) = state.release();
    return object;
}

Id pixel_pool_new(std::uint32_t format, std::size_t width, std::size_t height) {
    define_classes();
    Id object = fnd::make_instance(g_pool_class);
    fnd::state_slot(object) = new Pool{format, width, height};
    return object;
}

Id key_pixel_format() { return define_classes(), g_key_format; }

}  // namespace media

namespace {

using media::pixel_buffer;

// Planar buffers answer the per-plane calls; packed ones answer the whole-buffer calls, as on macOS.
const Plane* plane_of(Id buffer, std::size_t index) {
    const PixelBuffer* state = pixel_buffer(buffer);
    if (state == nullptr || is_packed(state->format) || index >= state->planes.size()) return nullptr;
    return &state->planes[index];
}

std::int32_t buffer_create(void*, std::size_t width, std::size_t height, std::uint32_t format, Id, Id* out) {
    if (out == nullptr) return kInvalidArgument;
    *out = nullptr;
    if (width == 0 || height == 0) return kInvalidArgument;
    if (!media::pixel_format_known(format)) return kInvalidPixelFormat;
    *out = media::pixel_buffer_new(format, width, height);
    return *out != nullptr ? kSuccess : kAllocationFailed;
}

std::int32_t pool_create_buffer(void*, Id pool, Id* out) {
    if (out == nullptr) return kInvalidArgument;
    *out = nullptr;
    if (!fnd::is_kind(pool, g_pool_class)) return kInvalidArgument;
    const Pool& state = *fnd::state<Pool>(pool);
    *out = media::pixel_buffer_new(state.format, state.width, state.height);
    return *out != nullptr ? kSuccess : kAllocationFailed;
}

Id buffer_retain(Id buffer) { return buffer != nullptr ? objc::retain(buffer) : nullptr; }
void buffer_release(Id buffer) {
    if (buffer != nullptr) objc::release(buffer);
}

std::int32_t buffer_lock(Id buffer, std::uint64_t) {
    return pixel_buffer(buffer) != nullptr ? kSuccess : kInvalidArgument;
}

void* base_address(Id buffer) {
    const PixelBuffer* state = pixel_buffer(buffer);
    return state != nullptr ? state->memory : nullptr;
}
void* base_address_of_plane(Id buffer, std::size_t index) {
    const Plane* plane = plane_of(buffer, index);
    return plane != nullptr ? plane->data : nullptr;
}
std::size_t bytes_per_row(Id buffer) {
    const PixelBuffer* state = pixel_buffer(buffer);
    return state != nullptr ? state->planes[0].stride : 0;
}
std::size_t bytes_per_row_of_plane(Id buffer, std::size_t index) {
    const Plane* plane = plane_of(buffer, index);
    return plane != nullptr ? plane->stride : 0;
}
// Plane 0 of a packed buffer is the whole picture: the client sizes textures from it.
std::size_t width_of_plane(Id buffer, std::size_t index) {
    const PixelBuffer* state = pixel_buffer(buffer);
    return state != nullptr && index < state->planes.size() ? state->planes[index].width : 0;
}
std::size_t height_of_plane(Id buffer, std::size_t index) {
    const PixelBuffer* state = pixel_buffer(buffer);
    return state != nullptr && index < state->planes.size() ? state->planes[index].height : 0;
}
std::size_t buffer_width(Id buffer) {
    const PixelBuffer* state = pixel_buffer(buffer);
    return state != nullptr ? state->width : 0;
}
std::size_t buffer_height(Id buffer) {
    const PixelBuffer* state = pixel_buffer(buffer);
    return state != nullptr ? state->height : 0;
}
std::size_t data_size(Id buffer) {
    const PixelBuffer* state = pixel_buffer(buffer);
    return state != nullptr ? state->size : 0;
}
std::uint32_t pixel_format(Id buffer) {
    const PixelBuffer* state = pixel_buffer(buffer);
    return state != nullptr ? state->format : 0;
}

struct Size {
    double width, height;
};
Size encoded_size(Id buffer) {
    const PixelBuffer* state = pixel_buffer(buffer);
    return state != nullptr ? Size{static_cast<double>(state->width), static_cast<double>(state->height)} : Size{0, 0};
}

void* io_surface(Id) { return nullptr; }
std::size_t io_surface_alloc_size(void*) { return 0; }

// There is no Metal device to make textures on, so the cache cannot exist.
std::int32_t metal_cache_create(void*, Id, Id, Id, Id* out) {
    if (out != nullptr) *out = nullptr;
    return kError;
}
std::int32_t metal_texture_create(void*, Id, Id, Id, std::uint64_t, std::size_t, std::size_t, std::size_t, Id* out) {
    if (out != nullptr) *out = nullptr;
    return kError;
}
Id metal_texture(Id) { return nullptr; }

}  // namespace

loader::HostLibrary make_corevideo() {
    define_classes();
    loader::HostLibrary library{std::string(kCoreVideoInstallName)};
    define(library, "_CVPixelBufferCreate", &buffer_create);
    define(library, "_CVPixelBufferPoolCreatePixelBuffer", &pool_create_buffer);
    for (const char* name : {"_CVBufferRetain", "_CVPixelBufferRetain"}) define(library, name, &buffer_retain);
    for (const char* name : {"_CVBufferRelease", "_CVPixelBufferRelease"}) define(library, name, &buffer_release);
    for (const char* name : {"_CVPixelBufferLockBaseAddress", "_CVPixelBufferUnlockBaseAddress"})
        define(library, name, &buffer_lock);
    define(library, "_CVPixelBufferGetBaseAddress", &base_address);
    define(library, "_CVPixelBufferGetBaseAddressOfPlane", &base_address_of_plane);
    define(library, "_CVPixelBufferGetBytesPerRow", &bytes_per_row);
    define(library, "_CVPixelBufferGetBytesPerRowOfPlane", &bytes_per_row_of_plane);
    define(library, "_CVPixelBufferGetWidth", &buffer_width);
    define(library, "_CVPixelBufferGetHeight", &buffer_height);
    define(library, "_CVPixelBufferGetWidthOfPlane", &width_of_plane);
    define(library, "_CVPixelBufferGetHeightOfPlane", &height_of_plane);
    define(library, "_CVPixelBufferGetDataSize", &data_size);
    define(library, "_CVPixelBufferGetPixelFormatType", &pixel_format);
    define(library, "_CVPixelBufferGetIOSurface", &io_surface);
    define(library, "_CVImageBufferGetEncodedSize", &encoded_size);
    define(library, "_CVMetalTextureCacheCreate", &metal_cache_create);
    define(library, "_CVMetalTextureCacheCreateTextureFromImage", &metal_texture_create);
    define(library, "_CVMetalTextureGetTexture", &metal_texture);
    define(library, "_kCVPixelBufferPixelFormatTypeKey", &g_key_format);
    define(library, "_kCVPixelBufferWidthKey", &g_key_width);
    define(library, "_kCVPixelBufferHeightKey", &g_key_height);
    define(library, "_kCVPixelBufferIOSurfacePropertiesKey", &g_key_iosurface);
    define(library, "_kCVPixelBufferMetalCompatibilityKey", &g_key_metal);
    define(library, "_kCVPixelBufferCGImageCompatibilityKey", &g_key_cgimage);
    define(library, "_kCVPixelBufferCGBitmapContextCompatibilityKey", &g_key_cgbitmap);
    return library;
}

loader::HostLibrary make_iosurface() {
    loader::HostLibrary library{std::string(kIOSurfaceInstallName)};
    define(library, "_IOSurfaceGetAllocSize", &io_surface_alloc_size);
    static std::deque<fnd::Id> keys;
    for (const char* name :
         {"IOSurfaceAllocSize", "IOSurfaceBytesPerElement", "IOSurfaceBytesPerRow", "IOSurfaceHeight",
          "IOSurfacePixelFormat", "IOSurfaceWidth"}) {
        define(library, std::string("_k") + name, &keys.emplace_back(fnd::constant_string(name)));
    }
    return library;
}

}  // namespace nightcap::darwin
