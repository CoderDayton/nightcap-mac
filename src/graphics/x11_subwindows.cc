// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "x11_subwindows.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "x11_client.h"
#include "x11_cutout.h"

namespace nightcap::graphics {
namespace {

using x11::Id;
using x11::Xlib;

// XCreateWindow's value masks and constants.
constexpr unsigned long kBitGravity = 1UL << 4;
constexpr int kNorthWest = 1;
constexpr int kRedirectAutomatic = 0;

// What a window shows, kept as its background.
struct Picture {
    Id pixmap = 0;
    int width = 0, height = 0;
};

}  // namespace

struct X11Subwindows::Child : ViewSurfaces::Child {
    Id window = 0;
    // Inside `window` and cut off by it, for Vulkan. The swapchain sizes it: X11 refuses a present whose size isn't the
    // window's, so one that followed the view would stay stale for as long as the view is being resized.
    Id canvas = 0;
    int x = 0, y = 0, width = 1, height = 1;
    bool shown = false;
    Picture picture;
    // What Vulkan drew, while the child is off the screen: the server forgets an unmapped window's contents.
    Picture hidden;
};

struct X11Subwindows::Impl {
    const Xlib& x;
    void* display;
    SDL_Window* sdl;
    Id window;
    int depth = 24;
    void* gc = nullptr;
    // Without a compositor, a covered window loses what Vulkan drew in it.
    bool keep_covered = false;
    // Room to grow into: the server repeats a background past its edge until the next paint.
    int room = 0;
    Picture picture = {};
    // Bottom first.
    std::vector<Child*> children = {};
    std::vector<std::uint32_t> scratch = {};
    std::optional<X11Cutout> cutout = {};

    ~Impl() {
        for (Child* child : children) Drop(child);
        if (picture.pixmap != 0) {
            x.set_background(display, window, 0);
            x.free_pixmap(display, picture.pixmap);
        }
        if (gc != nullptr) x.free_gc(display, gc);
        x.flush(display);
    }

    void Drop(Child* child) const {
        x.destroy_window(display, child->window);
        if (child->picture.pixmap != 0) x.free_pixmap(display, child->picture.pixmap);
        if (child->hidden.pixmap != 0) x.free_pixmap(display, child->hidden.pixmap);
        delete child;
    }

    void Hide(Child& child) const {
        if (child.canvas != 0 && child.presented.width > 0) {
            const auto width = static_cast<unsigned>(child.width), height = static_cast<unsigned>(child.height);
            child.hidden = {
                x.create_pixmap(display, window, width, height, static_cast<unsigned>(depth)), child.width,
                child.height};
            // Covered parts aren't copied.
            x.set_foreground(display, gc, 0xff000000U);
            x.fill(display, child.hidden.pixmap, gc, 0, 0, width, height);
            x.copy_area(display, child.canvas, child.hidden.pixmap, gc, 0, 0, width, height, 0, 0);
        }
        x.unmap(display, child.window);
    }

    void Reveal(Child& child) const {
        const Picture last = std::exchange(child.hidden, {});
        const bool fits = last.pixmap != 0 && last.width == child.width && last.height == child.height;
        if (fits) x.set_background(display, child.canvas, last.pixmap);
        x.map(display, child.window);
        // Only for the map: a background would be repeated as the child grows.
        if (fits) x.set_background(display, child.canvas, 0);
        if (last.pixmap != 0) x.free_pixmap(display, last.pixmap);
    }

    void Put(const Picture& to, const std::uint32_t* pixels, std::size_t stride, const Box& box, bool opaque) {
        const int width = box.x1 - box.x0, height = box.y1 - box.y0;
        const auto* from = reinterpret_cast<const char*>(pixels) + static_cast<std::size_t>(box.y0) * stride +
                           static_cast<std::size_t>(box.x0) * 4;
        // Alpha shows through a window that has it.
        if (opaque && depth == 32) {
            scratch.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
            std::uint32_t* out = scratch.data();
            for (int y = 0; y < height; ++y) {
                const auto* row = reinterpret_cast<const std::uint32_t*>(from + static_cast<std::size_t>(y) * stride);
                out = std::transform(row, row + width, out, [](std::uint32_t pixel) { return pixel | 0xff000000U; });
            }
            from = reinterpret_cast<const char*>(scratch.data());
            stride = static_cast<std::size_t>(width) * 4;
        }
        x11::Upload(x, display, to.pixmap, gc, depth, from, stride, box.x0, box.y0, width, height);
    }

    PaintResult Show(Id on, Picture& held, const std::uint32_t* pixels, int width, int height, std::size_t stride,
                     const Damage& damage, bool opaque, int extra) {
        if (pixels == nullptr || width <= 0 || height <= 0) return PaintResult::kFailed;
        const bool all_new = held.pixmap == 0 || held.width != width || held.height != height;
        if (!all_new && damage.empty()) return PaintResult::kShown;
        if (all_new) {
            const Id fresh = x.create_pixmap(display, window, static_cast<unsigned>(width + extra),
                                             static_cast<unsigned>(height + extra), static_cast<unsigned>(depth));
            const Id old = std::exchange(held.pixmap, fresh);
            held.width = width, held.height = height;
            if (extra > 0) {
                const auto* const last = reinterpret_cast<const std::uint32_t*>(
                    reinterpret_cast<const char*>(pixels) + static_cast<std::size_t>(height - 1) * stride);
                x.set_foreground(display, gc, last[width - 1] | (opaque ? 0xff000000U : 0U));
                x.fill(display, fresh, gc, 0, 0, static_cast<unsigned>(width + extra),
                       static_cast<unsigned>(height + extra));
            }
            Put(held, pixels, stride, {0, 0, width, height}, opaque);
            x.set_background(display, on, fresh);
            x.clear_area(display, on, 0, 0, 0, 0, 0);
            if (old != 0) x.free_pixmap(display, old);
        } else {
            std::vector<Box> changed;
            for (Box box : damage.boxes()) {
                box = {std::max(box.x0, 0), std::max(box.y0, 0), std::min(box.x1, width), std::min(box.y1, height)};
                if (box.empty()) continue;
                Put(held, pixels, stride, box, opaque);
                changed.push_back(box);
            }
            // A server may have copied the background when it was set.
            x.set_background(display, on, held.pixmap);
            for (const Box& box : changed) {
                x.clear_area(display, on, box.x0, box.y0, static_cast<unsigned>(box.x1 - box.x0),
                             static_cast<unsigned>(box.y1 - box.y0), 0);
            }
        }
        x.flush(display);
        return PaintResult::kShown;
    }
};

X11Subwindows::X11Subwindows(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
X11Subwindows::~X11Subwindows() = default;

std::unique_ptr<X11Subwindows> X11Subwindows::Open(SDL_Window* window, bool opaque) {
    const Xlib* const x = x11::Load();
    if (window == nullptr || x == nullptr) return nullptr;
    void* const display = x11::DisplayOf(window);
    const Id own = x11::WindowOf(window);
    x11::Attributes now{};
    if (display == nullptr || own == 0 || x->get_attributes(display, own, &now) == 0) return nullptr;
    // Paints are 32-bit pixels.
    if (now.depth != 24 && now.depth != 32) return nullptr;
    std::unique_ptr<Impl> impl(new Impl{*x, display, window, own});
    impl->depth = now.depth;
    impl->gc = x->create_gc(display, own, 0, nullptr);
    if (impl->gc == nullptr) return nullptr;
    // Plain until the first paint, so what a layer leaves behind is cleared.
    impl->picture.pixmap = x->create_pixmap(display, own, 1, 1, static_cast<unsigned>(now.depth));
    x->set_foreground(display, impl->gc, opaque ? 0xff000000U : 0U);
    x->fill(display, impl->picture.pixmap, impl->gc, 0, 0, 1, 1);
    x->set_background(display, own, impl->picture.pixmap);
    x->clear_area(display, own, 0, 0, 0, 0, 0);
    const std::string compositor = "_NET_WM_CM_S" + std::to_string(x->default_screen(display));
    impl->keep_covered =
        x->redirect_window != nullptr && x->selection_owner(display, x->atom(display, compositor.c_str(), 0)) == 0;
    if ((SDL_GetWindowFlags(window) & SDL_WINDOW_RESIZABLE) != 0) impl->room = 256;
    if (X11Cutout::Needs(*x, display, now)) impl->cutout.emplace(*x, display, own);
    return std::make_unique<X11Subwindows>(std::move(impl));
}

bool X11Subwindows::MustCut(SDL_Window* window) {
    const Xlib* const x = x11::Load();
    if (window == nullptr || x == nullptr) return false;
    void* const display = x11::DisplayOf(window);
    const Id own = x11::WindowOf(window);
    x11::Attributes now{};
    return display != nullptr && own != 0 && x->get_attributes(display, own, &now) != 0 &&
           X11Cutout::Needs(*x, display, now);
}

VulkanSwapchain::SurfaceTarget X11Subwindows::Target(ViewSurfaces::Child& child) const {
    const Impl& s = *impl_;
    auto& on = static_cast<Child&>(child);
    if (on.canvas == 0) {
        x11::SetAttributes look{};
        look.bit_gravity = kNorthWest;
        on.canvas = s.x.create_window(s.display, on.window, 0, 0, 1, 1, 0, 0, 0, nullptr, kBitGravity, &look);
        s.x.map(s.display, on.canvas);
        s.x.flush(s.display);
    }
    VulkanSwapchain::SurfaceTarget target;
    target.display = s.display;
    target.x11_window = on.canvas;
    target.presented = &child.presented;
    if (impl_->cutout) target.after_present = [impl = impl_.get()] { impl->cutout->Changed(); };
    return target;
}

ViewSurfaces::Child* X11Subwindows::Add() {
    Impl& s = *impl_;
    // No background, so nothing flashes before its first picture; what it had stays in place as it is resized.
    x11::SetAttributes look{};
    look.bit_gravity = kNorthWest;
    const Id window = s.x.create_window(s.display, s.window, 0, 0, 1, 1, 0, 0, 0, nullptr, kBitGravity, &look);
    if (window == 0) return nullptr;
    // The pointer stays on SDL's window.
    x11::PassPointer(s.x, s.display, window);
    if (s.keep_covered) s.x.redirect_window(s.display, window, kRedirectAutomatic);
    s.x.flush(s.display);
    auto* const child = new Child;
    child->window = window;
    s.children.push_back(child);
    return child;
}

void X11Subwindows::Remove(ViewSurfaces::Child* child) {
    if (child == nullptr) return;
    std::erase(impl_->children, child);
    impl_->Drop(static_cast<Child*>(child));
    impl_->x.flush(impl_->display);
}

void X11Subwindows::Place(ViewSurfaces::Child& child, int x, int y, int width, int height, LastPicture) {
    auto& to = static_cast<Child&>(child);
    width = std::max(width, 1);
    height = std::max(height, 1);
    if (to.x == x && to.y == y && to.width == width && to.height == height) return;
    to.x = x, to.y = y, to.width = width, to.height = height;
    impl_->x.move_resize(impl_->display, to.window, x, y, static_cast<unsigned>(width), static_cast<unsigned>(height));
    impl_->x.flush(impl_->display);
    if (impl_->cutout) impl_->cutout->Changed();
}

std::vector<const ViewSurfaces::Child*> X11Subwindows::Over() const {
    std::vector<const ViewSurfaces::Child*> over;
    for (const Child* child : impl_->children) {
        if (child->shown) over.push_back(child);
    }
    return over;
}

void X11Subwindows::Stack(const std::vector<ViewSurfaces::Child*>& over) {
    Impl& s = *impl_;
    if (std::ranges::equal(over, Over())) return;
    std::vector<Child*> stacked;
    for (Child* child : s.children) {
        if (std::ranges::contains(over, child)) continue;
        if (std::exchange(child->shown, false)) s.Hide(*child);
        stacked.push_back(child);
    }
    // Top first, as Xlib has it.
    std::vector<Id> order;
    for (auto each = over.rbegin(); each != over.rend(); ++each) order.push_back(static_cast<Child*>(*each)->window);
    if (!order.empty()) {
        s.x.raise(s.display, order.front());
        s.x.restack(s.display, order.data(), static_cast<int>(order.size()));
    }
    for (ViewSurfaces::Child* each : over) {
        auto* const child = static_cast<Child*>(each);
        if (!std::exchange(child->shown, true)) s.Reveal(*child);
        stacked.push_back(child);
    }
    s.children = std::move(stacked);
    s.x.flush(s.display);
    if (s.cutout) s.cutout->Changed();
}

void X11Subwindows::Refresh(bool) {}

PaintResult X11Subwindows::Paint(const std::uint32_t* pixels, int width, int height, std::size_t stride,
                                 const Damage& damage, bool opaque) {
    if (impl_->cutout) impl_->cutout->Changed();
    return impl_->Show(impl_->window, impl_->picture, pixels, width, height, stride, damage, opaque, impl_->room);
}

PaintResult X11Subwindows::PaintChild(ViewSurfaces::Child& child, const std::uint32_t* pixels, int width, int height,
                                      std::size_t stride, const Damage& damage, bool opaque) {
    auto& to = static_cast<Child&>(child);
    if (impl_->cutout) impl_->cutout->Changed();
    return impl_->Show(to.window, to.picture, pixels, width, height, stride, damage, opaque, 0);
}

bool X11Subwindows::Cut() {
    Impl& s = *impl_;
    if (!s.cutout || s.cutout->Settled()) return false;
    const auto now = X11Cutout::Clock::now();
    if (s.cutout->Due(now)) {
        std::vector<X11Cutout::Part> parts;
        if (s.picture.pixmap != 0) parts.push_back({s.picture.pixmap, 0, 0, s.picture.width, s.picture.height});
        for (const Child* child : s.children) {
            if (!child->shown) continue;
            if (child->canvas == 0) {
                const int width = std::min(child->width, child->picture.width);
                parts.push_back(
                    {child->picture.pixmap, child->x, child->y, width, std::min(child->height, child->picture.height)});
            } else {
                const int width = std::min(child->width, child->presented.width);
                parts.push_back(
                    {child->opaque ? 0 : child->canvas, child->x, child->y, width,
                     std::min(child->height, child->presented.height)});
            }
        }
        s.cutout->Cut(parts, now);
    }
    return !s.cutout->Settled();
}

}  // namespace nightcap::graphics
