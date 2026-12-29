// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/wayland_subsurfaces.h"

#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>
#include <sys/mman.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "nightcap/graphics/surface_commits.h"
#include "wayland_client.h"

namespace nightcap::graphics {
namespace {

using wl::Interface;
using wl::kArgb8888;
using wl::kXrgb8888;
using wl::Message;
using wl::Proxy;
using wl::Queue;
using wl::Wayland;

// wp_viewporter has no tables in libwayland-client.
const Interface* g_viewporter_types[2];
const Message kViewportRequests[] = {
    {"destroy", "", nullptr},
    {"set_source", "ffff", g_viewporter_types},
    {"set_destination", "ii", g_viewporter_types}};
const Interface kViewport{"wp_viewport", 1, 3, kViewportRequests, 0, nullptr};
const Message kViewporterRequests[] = {{"destroy", "", nullptr}, {"get_viewport", "no", g_viewporter_types}};
const Interface kViewporter{"wp_viewporter", 1, 2, kViewporterRequests, 0, nullptr};

const Wayland* wayland() {
    static const Wayland* const loaded = [] {
        const Wayland* w = wl::Load();
        if (w != nullptr) {
            g_viewporter_types[0] = &kViewport;
            g_viewporter_types[1] = w->surface;
        }
        return w;
    }();
    return loaded;
}

// A picture of the window's surface, mapped for as long as it lives.
struct Fill {
    Proxy* buffer = nullptr;
    std::byte* pixels = nullptr;
    std::size_t stride = 0, size = 0;
    int width = 0, height = 0;
    std::uint32_t format = kXrgb8888;
    // From its commit until the compositor has finished reading it.
    bool busy = false;
    // What was painted into other fills since this one was written.
    Damage missing;
};
// Oldest commit first.
using Fills = std::vector<std::unique_ptr<Fill>>;

// Brings `fill` up to date with `pixels`, of its size.
void Write(const Fills& fills, Fill& fill, const std::uint32_t* pixels, std::size_t stride, const Damage& damage) {
    for (const auto& held : fills) held->missing.Add(damage);
    for (Box box : fill.missing.boxes()) {
        box = {std::max(box.x0, 0), std::max(box.y0, 0), std::min(box.x1, fill.width), std::min(box.y1, fill.height)};
        if (box.empty()) continue;
        const std::size_t left = static_cast<std::size_t>(box.x0) * 4;
        const std::size_t across = static_cast<std::size_t>(box.x1 - box.x0) * 4;
        for (auto y = static_cast<std::size_t>(box.y0); y < static_cast<std::size_t>(box.y1); ++y) {
            std::memcpy(fill.pixels + y * fill.stride + left,
                        reinterpret_cast<const std::byte*>(pixels) + y * stride + left, across);
        }
    }
    fill.missing.Clear();
}

// `from`'s picture at `to`'s size, its last column and row repeated over what is new.
void Extend(const Fill& from, Fill& to) {
    const int width = std::min(from.width, to.width), height = std::min(from.height, to.height);
    const auto row = [](const Fill& fill, int y) {
        return reinterpret_cast<std::uint32_t*>(fill.pixels + static_cast<std::size_t>(y) * fill.stride);
    };
    for (int y = 0; y < to.height; ++y) {
        const std::uint32_t* const source = row(from, std::min(y, height - 1));
        std::uint32_t* const end = std::copy_n(source, width, row(to, y));
        std::fill_n(end, to.width - width, source[width - 1]);
    }
}

}  // namespace

PicturePart PartToFill(SurfacePixels picture, int width, int height) {
    const double across = picture.width, down = picture.height;
    const double shape = static_cast<double>(width) / height;
    const double used_across = std::min(across, down * shape), used_down = std::min(down, across / shape);
    return {(across - used_across) / 2, (down - used_down) / 2, used_across, used_down};
}

KeptPicture PartToKeep(SurfacePixels picture, int width, int height, double scale) {
    const auto side = [&](int pixels, int points) {
        const int shown = std::min(points, std::max(static_cast<int>(pixels / scale), 1));
        return std::pair(shown, std::min(shown * scale, 1.0 * pixels));
    };
    const auto [across, used_across] = side(picture.width, width);
    const auto [down, used_down] = side(picture.height, height);
    return {{0, 0, used_across, used_down}, across, down};
}

std::optional<InsidePart> PartInside(int x, int y, int width, int height, int window_width, int window_height) {
    if (x >= 0 && y >= 0 && x + width <= window_width && y + height <= window_height) return std::nullopt;
    const int left = std::clamp(-x, 0, width - 1), top = std::clamp(-y, 0, height - 1);
    return InsidePart{
        left, top, std::max(std::min(width, window_width - x) - left, 1),
        std::max(std::min(height, window_height - y) - top, 1)};
}

KeptPicture CutTo(const KeptPicture& picture, const InsidePart& inside) {
    const auto side = [](double from, double pixels, int points, int start, int length) {
        start = std::min(start, points - 1);
        length = std::min(length, points - start);
        const double scale = pixels / points;
        return std::tuple(from + start * scale, length * scale, length);
    };
    const PicturePart& part = picture.part;
    const auto [x, across, width] = side(part.x, part.width, picture.width, inside.x, inside.width);
    const auto [y, down, height] = side(part.y, part.height, picture.height, inside.y, inside.height);
    return {{x, y, across, down}, width, height};
}

struct WaylandSubsurfaces::Child : ViewSurfaces::Child {
    Proxy* surface = nullptr;
    Proxy* subsurface = nullptr;
    Proxy* viewport = nullptr;
    int x = 0, y = 0, width = 0, height = 0;
    LastPicture last = LastPicture::kKeepsSize;
    // Set while the child is on the screen and sticks out of the window. The presenting thread reads it.
    std::mutex inside_lock;
    std::optional<InsidePart> inside;
    bool present_cut = false;
    // Out of sight: a single pixel below the window's own surface.
    bool under = false;
    // Hidden or shown since its surface was last committed.
    bool switched = false;
    // Only for a child shown with `PaintChild`.
    Fills fills;
    int painted_width = 0, painted_height = 0;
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
    Fills fills;
    bool blank = true;
    bool cuts = false;
    std::uint32_t format = kXrgb8888;
    std::vector<Child*> children;
    // A new child starts above everything, a window attached to this one included, until the next `Stack`.
    bool added = false;
    bool moved = false;
    int geometry_width = 0, geometry_height = 0;
    // The window's size in pixels at the last fill that covered it; a painted fill of another size keeps.
    int sized_width = 0, sized_height = 0;

    explicit Impl(const Wayland& wayland) : w(wayland) {}

    ~Impl() {
        for (Child* child : children) Drop(child);
        for (const auto& fill : fills) DropFill(*fill);
        if (viewporter != nullptr) Destroy(viewporter, 0);
        if (subcompositor != nullptr) Destroy(subcompositor, 0);
        for (Proxy* global : {compositor, shm, registry}) {
            if (global != nullptr) Destroy(global, -1);
        }
        if (wrapper != nullptr) w.destroy_wrapper(wrapper);
        if (queue != nullptr) w.destroy_queue(queue);
        w.flush(display);
    }

    void Destroy(Proxy* proxy, int opcode) const { w.Destroy(proxy, opcode); }

    void Drop(Child* child) const {
        if (child->viewport != nullptr) Destroy(child->viewport, 0);
        Destroy(child->subsurface, 0);
        Destroy(child->surface, 0);
        for (const auto& fill : child->fills) DropFill(*fill);
        delete child;
    }

    void MoveTo(const Child& child, int x, int y) const {
        w.marshal(child.subsurface, 1, nullptr, w.version(child.subsurface), 0,
                  x + (child.inside ? child.inside->x : 0), y + (child.inside ? child.inside->y : 0));
    }

    // True when what is inside the window has changed.
    bool Cut(Child& child) const {
        int across = 0, down = 0;
        std::optional<InsidePart> inside;
        if (cuts && !child.under && child.viewport != nullptr && SDL_GetWindowSize(window, &across, &down)) {
            inside = PartInside(child.x, child.y, child.width, child.height, across, down);
        }
        if (child.inside == inside) return false;  // Only this thread changes it.
        const std::lock_guard guard(child.inside_lock);
        child.inside = inside;
        return true;
    }

    // For the next commit only: a part that reaches past the buffer it comes with is a protocol error.
    void ShowPart(const Child& child, const KeptPicture& picture) const {
        const auto fixed = [](double pixels) { return static_cast<int>(pixels * 256); };
        const PicturePart& part = picture.part;
        w.marshal(child.viewport, 1, nullptr, 1, 0, fixed(part.x), fixed(part.y), std::max(fixed(part.width), 1),
                  std::max(fixed(part.height), 1));
        w.marshal(child.viewport, 2, nullptr, 1, 0, picture.width, picture.height);
    }
    void ShowWhole(const Child& child) const {
        constexpr int kUnset = -256;
        w.marshal(child.viewport, 1, nullptr, 1, 0, kUnset, kUnset, kUnset, kUnset);
        w.marshal(child.viewport, 2, nullptr, 1, 0, child.width, child.height);
    }

    // A hidden child at its full size would stick out of a window made smaller, or show through a clear one.
    void Fit(Child& child) const {
        const bool hidden = child.under && child.viewport != nullptr;
        Cut(child);
        MoveTo(child, hidden ? 0 : child.x, hidden ? 0 : child.y);
        if (child.viewport == nullptr) return;
        w.marshal(child.viewport, 2, nullptr, 1, 0, hidden ? 1 : child.width, hidden ? 1 : child.height);
    }

    // Fits what the child shows now to its new size, as its next present may be a while off. Call with the commits held.
    void ShowLast(const Child& child) const {
        const SurfacePixels shown = child.presented;
        if (shown.width <= 0 || shown.height <= 0) return;
        KeptPicture kept{PartToFill(shown, child.width, child.height), child.width, child.height};
        if (child.last == LastPicture::kKeepsSize) {
            int points = 0, pixels = 0;
            if (!SDL_GetWindowSize(window, &points, nullptr) || !SDL_GetWindowSizeInPixels(window, &pixels, nullptr) ||
                points <= 0 || pixels <= 0) {
                return;
            }
            kept = PartToKeep(shown, child.width, child.height, static_cast<double>(pixels) / points);
        }
        ShowPart(child, child.inside ? CutTo(kept, *child.inside) : kept);
        w.marshal(child.surface, 6, nullptr, w.version(child.surface), 0);
        ShowWhole(child);
        w.flush(display);
    }

    void DropFill(const Fill& fill) const {
        Destroy(fill.buffer, 0);
        munmap(fill.pixels, fill.size);
    }
    static void Released(void* fill, Proxy*) { static_cast<Fill*>(fill)->busy = false; }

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

    std::unique_ptr<Fill> NewFill(int width, int height, std::uint32_t layout) const {
        auto fill = std::make_unique<Fill>();
        fill->width = width;
        fill->height = height;
        fill->format = layout;
        fill->stride = static_cast<std::size_t>(width) * 4;
        fill->size = fill->stride * static_cast<std::size_t>(height);
        fill->missing.Add({0, 0, width, height});
        const wl::Pool shared = w.OpenPool(shm, fill->size);
        if (shared.pool == nullptr) return nullptr;
        fill->pixels = shared.pixels;
        fill->buffer = w.MakeBuffer(shared.pool, 0, width, height, layout);
        Destroy(shared.pool, 1);
        if (fill->buffer == nullptr) {
            munmap(fill->pixels, fill->size);
            return nullptr;
        }
        static void (*listener[])(void) = {reinterpret_cast<void (*)(void)>(&Impl::Released)};
        w.add_listener(fill->buffer, listener, fill.get());
        return fill;
    }

    // One the compositor isn't reading, at the back of `held`.
    Fill* FreeFill(Fills& held, int width, int height, std::uint32_t layout) {
        constexpr std::size_t kMostFills = 3;
        w.dispatch_queue_pending(display, queue);
        std::erase_if(held, [&](const std::unique_ptr<Fill>& fill) {
            if (fill->busy || (fill->width == width && fill->height == height && fill->format == layout)) return false;
            DropFill(*fill);
            return true;
        });
        for (std::size_t i = held.size(); i-- > 0;) {
            if (held[i]->busy) continue;
            std::rotate(held.begin() + static_cast<std::ptrdiff_t>(i),
                        held.begin() + static_cast<std::ptrdiff_t>(i) + 1, held.end());
            return held.back().get();
        }
        std::unique_ptr<Fill> made = NewFill(width, height, layout);
        if (made == nullptr) return nullptr;
        // A compositor that never lets go, as for a covered window, must not grow the list.
        while (held.size() >= kMostFills) {
            DropFill(*held.front());
            held.erase(held.begin());
        }
        held.push_back(std::move(made));
        return held.back().get();
    }

    // Without `damage`, all of the fill is new.
    void Attach(Proxy* surface, Fill& fill, const Damage* damage) const {
        constexpr std::uint32_t kDamageBufferSince = 4;
        w.marshal(surface, 1, nullptr, w.version(surface), 0, fill.buffer, 0, 0);
        fill.busy = true;
        if (damage == nullptr || w.version(surface) < kDamageBufferSince) {
            w.marshal(surface, 2, nullptr, w.version(surface), 0, 0, 0, INT32_MAX, INT32_MAX);
            return;
        }
        for (const Box& box : damage->boxes()) {
            w.marshal(surface, 9, nullptr, w.version(surface), 0, box.x0, box.y0, box.x1 - box.x0, box.y1 - box.y0);
        }
    }

    // Without a `fill`, only what is pending on the surface.
    void Commit(Fill* fill, const Damage* damage = nullptr) {
        for (Child* child : children) {
            if (std::exchange(child->switched, false)) {
                if (child->inside && child->presented.width > 0) {
                    ShowLast(*child);
                    continue;
                }
                w.marshal(child->surface, 6, nullptr, w.version(child->surface), 0);
            }
        }
        if (fill != nullptr) Attach(parent, *fill, damage);
        // SDL calls the whole surface opaque whenever it is resized, and when it stops being faded.
        if ((fill != nullptr ? fill->format : format) == kArgb8888) {
            w.marshal(parent, 4, nullptr, w.version(parent), 0, nullptr);
        }
        // The window's own size, in this commit: else the frame takes the surface tree's bounds, which still
        // hold a child's old buffer until it next presents. Where the app draws its title bar, libdecor made the
        // xdg_surface, not SDL, and sends a size that includes the bar.
        int logical_width = 0, logical_height = 0;
        auto* xdg = static_cast<Proxy*>(SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                                               SDL_PROP_WINDOW_WAYLAND_XDG_SURFACE_POINTER, nullptr));
        if (xdg != nullptr && w.user_data(xdg) == w.user_data(parent) &&
            SDL_GetWindowSize(window, &logical_width, &logical_height) &&
            (logical_width != geometry_width || logical_height != geometry_height)) {
            w.marshal(xdg, 3, nullptr, w.version(xdg), 0, 0, 0, logical_width, logical_height);
            geometry_width = logical_width;
            geometry_height = logical_height;
        }
        w.marshal(parent, 6, nullptr, w.version(parent), 0);
        w.flush(display);
        moved = false;
        w.dispatch_queue_pending(display, queue);
    }
};

WaylandSubsurfaces::WaylandSubsurfaces(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
WaylandSubsurfaces::~WaylandSubsurfaces() = default;

std::unique_ptr<WaylandSubsurfaces> WaylandSubsurfaces::Open(SDL_Window* window, bool opaque) {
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
    impl->format = opaque ? kXrgb8888 : kArgb8888;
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

void WaylandSubsurfaces::CutToWindow() { impl_->cuts = true; }

VulkanSwapchain::SurfaceTarget WaylandSubsurfaces::Target(ViewSurfaces::Child& child) const {
    VulkanSwapchain::SurfaceTarget target;
    target.display = impl_->display;
    target.wayland_surface = static_cast<Child&>(child).surface;
    target.presented = &child.presented;
    if (!impl_->cuts) return target;
    auto& shown = static_cast<Child&>(child);
    target.before_present = [impl = impl_.get(), &shown](SurfacePixels next) {
        const std::lock_guard guard(shown.inside_lock);
        shown.present_cut = shown.inside.has_value() && next.width > 0 && next.height > 0;
        if (!shown.present_cut) return;
        const KeptPicture whole{
            {0, 0, static_cast<double>(next.width), static_cast<double>(next.height)}, shown.width, shown.height};
        impl->ShowPart(shown, CutTo(whole, *shown.inside));
    };
    target.after_present = [impl = impl_.get(), &shown] {
        if (std::exchange(shown.present_cut, false)) impl->ShowWhole(shown);
    };
    return target;
}

ViewSurfaces::Child* WaylandSubsurfaces::Add() {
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
    s.added = true;
    w.flush(s.display);
    return child;
}

void WaylandSubsurfaces::Remove(ViewSurfaces::Child* child) {
    if (child == nullptr) return;
    Impl& s = *impl_;
    std::erase(s.children, child);
    s.Drop(static_cast<Child*>(child));
    s.w.flush(s.display);
}

void WaylandSubsurfaces::Place(ViewSurfaces::Child& placed, int x, int y, int width, int height, LastPicture last) {
    auto& child = static_cast<Child&>(placed);
    width = std::max(width, 1);
    height = std::max(height, 1);
    const bool moved = child.x != x || child.y != y;
    const bool resized = child.width != width || child.height != height;
    child.last = last;
    child.x = x;
    child.y = y;
    if (resized) {
        const std::lock_guard guard(child.inside_lock);
        child.width = width;
        child.height = height;
    }
    if (child.under) return;
    const bool cut = impl_->Cut(child);
    if (moved || cut) {
        impl_->MoveTo(child, x, y);
        impl_->moved = true;
    }
    if (child.viewport == nullptr || (!resized && !cut)) return;
    // Applied by the child's next present, which scales its buffer to this size.
    impl_->w.marshal(child.viewport, 2, nullptr, 1, 0, width, height);
    constexpr std::chrono::milliseconds kWait{5};
    const SurfaceCommits::Hold hold = WindowSurfaceCommits().ForCommit(kWait);
    if (hold.held()) impl_->ShowLast(child);
}

std::vector<const ViewSurfaces::Child*> WaylandSubsurfaces::Over() const {
    std::vector<const ViewSurfaces::Child*> over;
    for (const Child* child : impl_->children) {
        if (!child->under) over.push_back(child);
    }
    return over;
}

void WaylandSubsurfaces::Stack(const std::vector<ViewSurfaces::Child*>& over) {
    Impl& s = *impl_;
    if (!std::exchange(s.added, false) && std::ranges::equal(over, Over())) return;
    const Wayland& w = s.w;
    std::vector<Child*> stacked;
    for (Child* child : s.children) {
        if (std::ranges::contains(over, child)) continue;
        if (!std::exchange(child->under, true)) {
            child->switched = true;
            s.Fit(*child);
        }
        w.marshal(child->subsurface, 3, nullptr, w.version(child->subsurface), 0, s.parent);  // place_below
        stacked.push_back(child);
    }
    Proxy* below = s.parent;
    for (ViewSurfaces::Child* const each : over) {
        auto* const child = static_cast<Child*>(each);
        if (std::exchange(child->under, false)) {
            child->switched = true;
            s.Fit(*child);
        }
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
    if (!resized) return s.Commit(nullptr);
    // The newest fill, kept out of `FreeFill`'s reach while it is copied.
    std::unique_ptr<Fill> last;
    if (!s.fills.empty()) {
        last = std::move(s.fills.back());
        s.fills.pop_back();
    }
    Fill* const fill = s.FreeFill(s.fills, width, height, s.format);
    if (fill != nullptr) {
        if (last != nullptr) {
            Extend(*last, *fill);
        } else {
            std::memset(fill->pixels, 0, fill->size);
        }
    }
    if (last != nullptr) s.fills.insert(fill != nullptr ? s.fills.begin() : s.fills.end(), std::move(last));
    if (fill == nullptr) return;
    fill->missing.Add({0, 0, width, height});
    s.blank = true;
    s.sized_width = width;
    s.sized_height = height;
    s.Commit(fill);
}

PaintResult WaylandSubsurfaces::Paint(const std::uint32_t* pixels, int width, int height, std::size_t stride,
                                      const Damage& damage, bool opaque) {
    Impl& s = *impl_;
    if (pixels == nullptr || width <= 0 || height <= 0) return PaintResult::kFailed;
    if (damage.empty() && !s.blank) return PaintResult::kShown;
    s.format = opaque ? kXrgb8888 : kArgb8888;
    Fill* const fill = s.FreeFill(s.fills, width, height, s.format);
    if (fill == nullptr) return PaintResult::kFailed;
    Write(s.fills, *fill, pixels, stride, damage);
    const SurfaceCommits::Hold hold = WindowSurfaceCommits().ForCommit();
    if (!hold.held()) return PaintResult::kBusy;
    int window_width = 0, window_height = 0;
    if (SDL_GetWindowSizeInPixels(s.window, &window_width, &window_height) && width == window_width &&
        height == window_height) {
        s.sized_width = width;
        s.sized_height = height;
    }
    s.Commit(fill, s.blank ? nullptr : &damage);
    s.blank = false;
    return PaintResult::kShown;
}

PaintResult WaylandSubsurfaces::PaintChild(ViewSurfaces::Child& painted, const std::uint32_t* pixels, int width,
                                           int height, std::size_t stride, const Damage& damage, bool opaque) {
    auto& child = static_cast<Child&>(painted);
    Impl& s = *impl_;
    if (pixels == nullptr || width <= 0 || height <= 0) return PaintResult::kFailed;
    const bool all_new = child.painted_width != width || child.painted_height != height;
    if (damage.empty() && !all_new) return PaintResult::kShown;
    Fill* const fill = s.FreeFill(child.fills, width, height, opaque ? kXrgb8888 : kArgb8888);
    if (fill == nullptr) {
        child.painted_width = child.painted_height = 0;
        for (const auto& held : child.fills) held->missing.Add({0, 0, held->width, held->height});
        return PaintResult::kFailed;
    }
    Write(child.fills, *fill, pixels, stride, damage);
    s.Attach(child.surface, *fill, all_new ? nullptr : &damage);
    s.w.marshal(child.surface, 6, nullptr, s.w.version(child.surface), 0);
    s.w.flush(s.display);
    child.painted_width = width;
    child.painted_height = height;
    return PaintResult::kShown;
}

}  // namespace nightcap::graphics
