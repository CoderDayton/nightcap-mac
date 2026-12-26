// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// ImageIO's encoder, which Qt copies a picture with. It writes a PNG whatever type is asked for: the only reader is
// the desktop's clipboard, and that wants a PNG.

#include <cstdint>
#include <mutex>
#include <optional>

#ifdef NIGHTCAP_HAVE_CAIRO
#include <cairo.h>
#endif

#include "graphics/cg.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

using fnd::Id;

struct Destination {
    Id data = nullptr;
    Id image = nullptr;
};
fnd::Class g_destination_class;

void destination_dealloc(Id self, objc::Sel) {
    const auto* destination = fnd::state<Destination>(self);
    objc::release(destination->data);
    if (destination->image != nullptr) objc::release(destination->image);
    delete destination;
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

Id destination_create(Id data, Id, std::size_t, Id) {
#ifdef NIGHTCAP_HAVE_CAIRO
    if (data == nullptr) return nullptr;
    static std::once_flag once;
    std::call_once(once, [] {
        g_destination_class = fnd::Builder("CGImageDestination", &objc::g_nsobject_class)
                                  .ivar("_impl")
                                  .method("dealloc", destination_dealloc)
                                  .finish();
    });
    Id self = fnd::make_instance(g_destination_class);
    fnd::state_slot(self) = new Destination{objc::retain(data)};
    return self;
#else
    (void)data;
    return nullptr;
#endif
}

void destination_add_image(Id self, Id image, Id) {
    if (self == nullptr || image == nullptr) return;
    auto* destination = fnd::state<Destination>(self);
    if (destination->image == nullptr) destination->image = objc::retain(image);
}

bool destination_finalize(Id self) {
#ifdef NIGHTCAP_HAVE_CAIRO
    if (self == nullptr) return false;
    const auto* destination = fnd::state<Destination>(self);
    const std::optional<cg::PixelView> view = cg::image_view(destination->image);
    if (!view || view->mask) return false;
    // Cairo only reads them.
    auto* pixels = reinterpret_cast<unsigned char*>(const_cast<std::uint32_t*>(view->argb));
    cairo_surface_t* surface = cairo_image_surface_create_for_data(
        pixels, view->opaque != 0 ? CAIRO_FORMAT_RGB24 : CAIRO_FORMAT_ARGB32, static_cast<int>(view->width),
        static_cast<int>(view->height), static_cast<int>(view->stride * 4));
    const auto append = [](void* data, const unsigned char* bytes, unsigned length) {
        fnd::msg<void, const void*, std::uint64_t>(static_cast<Id>(data), "appendBytes:length:", bytes, length);
        return CAIRO_STATUS_SUCCESS;
    };
    const cairo_status_t status = cairo_surface_write_to_png_stream(surface, append, destination->data);
    cairo_surface_destroy(surface);
    return status == CAIRO_STATUS_SUCCESS;
#else
    (void)self;
    return false;
#endif
}

}  // namespace

void register_image_io(loader::HostLibrary& library) {
    define(library, "_CGImageDestinationCreateWithData", &destination_create);
    define(library, "_CGImageDestinationAddImage", &destination_add_image);
    define(library, "_CGImageDestinationFinalize", &destination_finalize);
}

}  // namespace nightcap::darwin
