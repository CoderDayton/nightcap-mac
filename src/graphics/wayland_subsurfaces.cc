// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/wayland_subsurfaces.h"

#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <vector>

#include "nightcap/graphics/surface_commits.h"

namespace nightcap::graphics {
namespace {

// libwayland-client's stable ABI. SDL loads the library at run time, so Nightcap does the same and links nothing.
struct Proxy;
struct Queue;
struct Interface;
struct Message {
    const char* name;
    const char* signature;
    const Interface** types;
};
struct Interface {
    const char* name;
    int version;
    int method_count;
    const Message* methods;
    int event_count;
    const Message* events;
};

constexpr std::uint32_t kDestroy = 1;  // WL_MARSHAL_FLAG_DESTROY
constexpr std::uint32_t kXrgb8888 = 1;

struct Wayland {
    Queue* (*create_queue)(Proxy*);
    void (*destroy_queue)(Queue*);
    Proxy* (*create_wrapper)(Proxy*);
    void (*destroy_wrapper)(Proxy*);
    void (*set_queue)(Proxy*, Queue*);
    Proxy* (*marshal)(Proxy*, std::uint32_t, const Interface*, std::uint32_t, std::uint32_t, ...);
    int (*add_listener)(Proxy*, void (**)(void), void*);
    int (*roundtrip_queue)(Proxy*, Queue*);
    int (*dispatch_queue_pending)(Proxy*, Queue*);
    int (*flush)(Proxy*);
    std::uint32_t (*version)(Proxy*);
    void (*destroy_proxy)(Proxy*);
    const Interface* registry;
    const Interface* compositor;
    const Interface* subcompositor;
    const Interface* surface;
    const Interface* subsurface;
    const Interface* region;
    const Interface* shm;
    const Interface* shm_pool;
    const Interface* buffer;
};

// wp_viewporter has no tables in libwayland-client.
const Interface* g_viewporter_types[2];
const Message kViewportRequests[] = {
    {"destroy", "", nullptr},
    {"set_source", "ffff", g_viewporter_types},
    {"set_destination", "ii", g_viewporter_types}};
const Interface kViewport{"wp_viewport", 1, 3, kViewportRequests, 0, nullptr};
const Message kViewporterRequests[] = {{"destroy", "", nullptr}, {"get_viewport", "no", g_viewporter_types}};
const Interface kViewporter{"wp_viewporter", 1, 2, kViewporterRequests, 0, nullptr};

template <typename T>
bool load(void* library, const char* name, T& out) {
    out = reinterpret_cast<T>(dlsym(library, name));
    return out != nullptr;
}

const Wayland* wayland() {
    static const Wayland* const loaded = []() -> const Wayland* {
        void* library = dlopen("libwayland-client.so.0", RTLD_NOW | RTLD_LOCAL);
        if (library == nullptr) return nullptr;
        static Wayland w{};
        const bool all =
            load(library, "wl_display_create_queue", w.create_queue) &&
            load(library, "wl_event_queue_destroy", w.destroy_queue) &&
            load(library, "wl_proxy_create_wrapper", w.create_wrapper) &&
            load(library, "wl_proxy_wrapper_destroy", w.destroy_wrapper) &&
            load(library, "wl_proxy_set_queue", w.set_queue) && load(library, "wl_proxy_marshal_flags", w.marshal) &&
            load(library, "wl_proxy_add_listener", w.add_listener) &&
            load(library, "wl_display_roundtrip_queue", w.roundtrip_queue) &&
            load(library, "wl_display_dispatch_queue_pending", w.dispatch_queue_pending) &&
            load(library, "wl_display_flush", w.flush) && load(library, "wl_proxy_get_version", w.version) &&
            load(library, "wl_proxy_destroy", w.destroy_proxy) && load(library, "wl_registry_interface", w.registry) &&
            load(library, "wl_compositor_interface", w.compositor) &&
            load(library, "wl_subcompositor_interface", w.subcompositor) &&
            load(library, "wl_surface_interface", w.surface) &&
            load(library, "wl_subsurface_interface", w.subsurface) && load(library, "wl_region_interface", w.region) &&
            load(library, "wl_shm_interface", w.shm) && load(library, "wl_shm_pool_interface", w.shm_pool) &&
            load(library, "wl_buffer_interface", w.buffer);
        if (!all) return nullptr;
        g_viewporter_types[0] = &kViewport;
        g_viewporter_types[1] = w.surface;
        return &w;
    }();
    return loaded;
}

struct Fill {
    Proxy* buffer = nullptr;
    int width = 0;
    int height = 0;
};

}  // namespace

struct WaylandSubsurfaces::Child {
    Proxy* surface = nullptr;
    Proxy* subsurface = nullptr;
    Proxy* viewport = nullptr;
    int x = 0, y = 0, width = 0, height = 0;
    // Stacked below the window's own surface, so it does not show.
    bool under = false;
};

struct WaylandSubsurfaces::Impl {
    const Wayland& w;
    SDL_Window* window = nullptr;
    Proxy* display = nullptr;
    Proxy* parent = nullptr;
    Queue* queue = nullptr;
    Proxy* wrapper = nullptr;
    Proxy* registry = nullptr;
    Proxy* compositor = nullptr;
    Proxy* subcompositor = nullptr;
    Proxy* viewporter = nullptr;
    Proxy* shm = nullptr;
    Fill fill;
    // Kept until the next fill: the compositor may still read it.
    Fill old_fill;
    std::vector<Child*> children;
    bool moved = false;
    int geometry_width = 0, geometry_height = 0;
    // The window's size in pixels at the last fill that covered it; a painted fill of another size keeps.
    int sized_width = 0, sized_height = 0;

    explicit Impl(const Wayland& wayland) : w(wayland) {}

    ~Impl() {
        for (Child* child : children) Drop(child);
        DropFill(fill);
        DropFill(old_fill);
        if (viewporter != nullptr) Destroy(viewporter, 0);
        if (subcompositor != nullptr) Destroy(subcompositor, 0);
        for (Proxy* global : {compositor, shm, registry}) {
            if (global != nullptr) Destroy(global, -1);
        }
        if (wrapper != nullptr) w.destroy_wrapper(wrapper);
        if (queue != nullptr) w.destroy_queue(queue);
        w.flush(display);
    }

    // A destructor request when the interface has one; otherwise only the client's proxy goes.
    void Destroy(Proxy* proxy, int opcode) const {
        if (opcode >= 0) {
            w.marshal(proxy, static_cast<std::uint32_t>(opcode), nullptr, w.version(proxy), kDestroy);
        } else {
            w.destroy_proxy(proxy);
        }
    }

    void Drop(Child* child) const {
        if (child->viewport != nullptr) Destroy(child->viewport, 0);
        Destroy(child->subsurface, 0);
        Destroy(child->surface, 0);
        delete child;
    }

    void DropFill(Fill& f) const {
        if (f.buffer != nullptr) Destroy(f.buffer, 0);
        f = {};
    }

    static void Global(void* data, Proxy* registry, std::uint32_t name, const char* interface, std::uint32_t version) {
        auto* self = static_cast<Impl*>(data);
        const Wayland& w = self->w;
        const auto bind = [&](const Interface* kind, std::uint32_t most) {
            const std::uint32_t use = std::min(version, most);
            return w.marshal(registry, 0, kind, use, 0, name, kind->name, use, nullptr);
        };
        const std::string_view is(interface);
        if (is == "wl_compositor" && self->compositor == nullptr) self->compositor = bind(w.compositor, 4);
        if (is == "wl_subcompositor" && self->subcompositor == nullptr) self->subcompositor = bind(w.subcompositor, 1);
        if (is == "wp_viewporter" && self->viewporter == nullptr) self->viewporter = bind(&kViewporter, 1);
        if (is == "wl_shm" && self->shm == nullptr) self->shm = bind(w.shm, 1);
    }
    static void GlobalRemove(void*, Proxy*, std::uint32_t) {}

    // Black, or a copy of `source` (XRGB rows `source_stride` bytes apart, the fill's size).
    bool NewFill(int width, int height, const std::uint32_t* source = nullptr, std::size_t source_stride = 0) {
        const std::size_t stride = static_cast<std::size_t>(width) * 4;
        const std::size_t size = stride * static_cast<std::size_t>(height);
        const int fd = memfd_create("nightcap-window-fill", MFD_CLOEXEC);
        if (fd < 0) return false;
        bool made = false;
        if (ftruncate(fd, static_cast<off_t>(size)) == 0) {
            void* pixels = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (pixels != MAP_FAILED) {
                if (source == nullptr) {
                    std::memset(pixels, 0, size);  // Black where no view presents.
                } else {
                    for (int y = 0; y < height; ++y) {
                        std::memcpy(
                            static_cast<std::byte*>(pixels) + static_cast<std::size_t>(y) * stride,
                            reinterpret_cast<const std::byte*>(source) + static_cast<std::size_t>(y) * source_stride,
                            stride);
                    }
                }
                munmap(pixels, size);
                Proxy* pool =
                    w.marshal(shm, 0, w.shm_pool, w.version(shm), 0, nullptr, fd, static_cast<std::int32_t>(size));
                Proxy* buffer = w.marshal(pool, 0, w.buffer, w.version(pool), 0, nullptr, 0, width, height,
                                          static_cast<std::int32_t>(stride), kXrgb8888);
                Destroy(pool, 1);
                DropFill(old_fill);
                old_fill = fill;
                fill = {buffer, width, height};
                made = buffer != nullptr;
            }
        }
        close(fd);
        return made;
    }

    // Attaches the fill when it is new, sets the window geometry, and commits the window's surface.
    void Commit(bool attach) {
        if (attach) {
            w.marshal(parent, 1, nullptr, w.version(parent), 0, fill.buffer, 0, 0);
            w.marshal(parent, 2, nullptr, w.version(parent), 0, 0, 0, INT32_MAX, INT32_MAX);
        }
        // The window's own size, in this commit: else the frame takes the surface tree's bounds, which still
        // hold a child's old buffer until it next presents.
        int logical_width = 0, logical_height = 0;
        auto* xdg = static_cast<Proxy*>(SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                                               SDL_PROP_WINDOW_WAYLAND_XDG_SURFACE_POINTER, nullptr));
        if (xdg != nullptr && SDL_GetWindowSize(window, &logical_width, &logical_height) &&
            (logical_width != geometry_width || logical_height != geometry_height)) {
            w.marshal(xdg, 3, nullptr, w.version(xdg), 0, 0, 0, logical_width, logical_height);
            geometry_width = logical_width;
            geometry_height = logical_height;
        }
        w.marshal(parent, 6, nullptr, w.version(parent), 0);
        w.flush(display);
        moved = false;
        // Buffer releases and surface events land here and are only drained.
        w.dispatch_queue_pending(display, queue);
    }
};

WaylandSubsurfaces::WaylandSubsurfaces(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
WaylandSubsurfaces::~WaylandSubsurfaces() = default;

std::unique_ptr<WaylandSubsurfaces> WaylandSubsurfaces::Open(SDL_Window* window) {
    const char* driver = SDL_GetCurrentVideoDriver();
    if (window == nullptr || driver == nullptr || std::string_view(driver) != "wayland") return nullptr;
    const Wayland* w = wayland();
    if (w == nullptr) return nullptr;
    const SDL_PropertiesID properties = SDL_GetWindowProperties(window);
    auto* display =
        static_cast<Proxy*>(SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr));
    auto* parent =
        static_cast<Proxy*>(SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr));
    if (display == nullptr || parent == nullptr) return nullptr;

    auto impl = std::make_unique<Impl>(*w);
    impl->window = window;
    impl->display = display;
    impl->parent = parent;
    // A queue of our own, so SDL's dispatching never sees these objects' events.
    impl->queue = w->create_queue(display);
    impl->wrapper = w->create_wrapper(display);
    if (impl->queue == nullptr || impl->wrapper == nullptr) return nullptr;
    w->set_queue(impl->wrapper, impl->queue);
    impl->registry = w->marshal(impl->wrapper, 1, w->registry, w->version(impl->wrapper), 0, nullptr);
    static void (*listener[])(void) = {
        reinterpret_cast<void (*)(void)>(&Impl::Global), reinterpret_cast<void (*)(void)>(&Impl::GlobalRemove)};
    if (impl->registry == nullptr || w->add_listener(impl->registry, listener, impl.get()) != 0) return nullptr;
    if (w->roundtrip_queue(display, impl->queue) < 0) return nullptr;
    if (impl->compositor == nullptr || impl->subcompositor == nullptr || impl->shm == nullptr) {
        std::fputs("  [wayland] the compositor offers no subsurfaces\n", stderr);
        return nullptr;
    }
    return std::make_unique<WaylandSubsurfaces>(std::move(impl));
}

void* WaylandSubsurfaces::display() const { return impl_->display; }
void* WaylandSubsurfaces::surface(const Child& child) { return child.surface; }

WaylandSubsurfaces::Child* WaylandSubsurfaces::Add() {
    Impl& s = *impl_;
    const Wayland& w = s.w;
    auto* child = new Child;
    child->surface = w.marshal(s.compositor, 0, w.surface, w.version(s.compositor), 0, nullptr);
    if (child->surface == nullptr) {
        delete child;
        return nullptr;
    }
    child->subsurface =
        w.marshal(s.subcompositor, 1, w.subsurface, w.version(s.subcompositor), 0, nullptr, child->surface, s.parent);
    // Presents show as they come, not with the window's commits.
    w.marshal(child->subsurface, 5, nullptr, w.version(child->subsurface), 0);
    // An empty input region: the pointer stays on SDL's surface.
    Proxy* region = w.marshal(s.compositor, 1, w.region, w.version(s.compositor), 0, nullptr);
    w.marshal(child->surface, 5, nullptr, w.version(child->surface), 0, region);
    s.Destroy(region, 0);
    if (s.viewporter != nullptr) {
        child->viewport = w.marshal(s.viewporter, 1, &kViewport, w.version(s.viewporter), 0, nullptr, child->surface);
    }
    w.marshal(child->surface, 6, nullptr, w.version(child->surface), 0);
    s.children.push_back(child);
    w.flush(s.display);
    return child;
}

void WaylandSubsurfaces::Remove(Child* child) {
    if (child == nullptr) return;
    Impl& s = *impl_;
    std::erase(s.children, child);
    s.Drop(child);
    s.w.flush(s.display);
}

void WaylandSubsurfaces::Place(Child& child, int x, int y, int width, int height) {
    width = std::max(width, 1);
    height = std::max(height, 1);
    if (child.x == x && child.y == y && child.width == width && child.height == height) return;
    const Wayland& w = impl_->w;
    if (child.x != x || child.y != y) {
        w.marshal(child.subsurface, 1, nullptr, w.version(child.subsurface), 0, x, y);
        impl_->moved = true;
    }
    // Applied by the child's next present, which scales its buffer to this size.
    if (child.viewport != nullptr && (child.width != width || child.height != height)) {
        w.marshal(child.viewport, 2, nullptr, 1, 0, width, height);
    }
    child.x = x;
    child.y = y;
    child.width = width;
    child.height = height;
}

std::vector<const WaylandSubsurfaces::Child*> WaylandSubsurfaces::Over() const {
    std::vector<const Child*> over;
    for (const Child* child : impl_->children) {
        if (!child->under) over.push_back(child);
    }
    return over;
}

void WaylandSubsurfaces::Stack(const std::vector<Child*>& over) {
    if (std::ranges::equal(over, Over())) return;
    Impl& s = *impl_;
    const Wayland& w = s.w;
    std::vector<Child*> stacked;
    for (Child* child : s.children) {
        if (std::ranges::contains(over, child)) continue;
        child->under = true;
        w.marshal(child->subsurface, 3, nullptr, w.version(child->subsurface), 0, s.parent);  // place_below
        stacked.push_back(child);
    }
    Proxy* below = s.parent;
    for (Child* child : over) {
        child->under = false;
        w.marshal(child->subsurface, 2, nullptr, w.version(child->subsurface), 0, below);  // place_above
        below = child->surface;
        stacked.push_back(child);
    }
    s.children = std::move(stacked);
    s.moved = true;
}

void WaylandSubsurfaces::Refresh(bool wanted) {
    Impl& s = *impl_;
    s.moved = s.moved || wanted;
    int width = 0, height = 0;
    if (!SDL_GetWindowSizeInPixels(s.window, &width, &height) || width <= 0 || height <= 0) return;
    const bool resized = width != s.sized_width || height != s.sized_height;
    if (!resized && !s.moved) return;
    const SurfaceCommits::Hold hold = WindowSurfaceCommits().ForCommit();
    if (!hold.held()) return;  // Tried again on the next frame.
    if (resized && !s.NewFill(width, height)) return;
    if (resized) {
        s.sized_width = width;
        s.sized_height = height;
    }
    s.Commit(resized);
}

PaintResult WaylandSubsurfaces::Paint(const std::uint32_t* pixels, int width, int height, std::size_t stride) {
    Impl& s = *impl_;
    if (pixels == nullptr || width <= 0 || height <= 0) return PaintResult::kFailed;
    const SurfaceCommits::Hold hold = WindowSurfaceCommits().ForCommit();
    if (!hold.held()) return PaintResult::kBusy;
    if (!s.NewFill(width, height, pixels, stride)) return PaintResult::kFailed;
    int window_width = 0, window_height = 0;
    if (SDL_GetWindowSizeInPixels(s.window, &window_width, &window_height) && width == window_width &&
        height == window_height) {
        s.sized_width = width;
        s.sized_height = height;
    }
    s.Commit(true);
    return PaintResult::kShown;
}

}  // namespace nightcap::graphics
