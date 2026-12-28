// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/attached_window.h"

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "nightcap/graphics/damage.h"
#include "nightcap/graphics/surface_commits.h"
#include "nightcap/graphics/wayland_subsurfaces.h"
#include "wayland_client.h"
#include "x11_attached_window.h"
#include "x11_client.h"

namespace nightcap::graphics {

namespace {

using wl::Proxy;
using wl::Wayland;

Proxy* PropertyOf(SDL_Window* window, const char* name) {
    return static_cast<Proxy*>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), name, nullptr));
}
Proxy* SurfaceOf(SDL_Window* window) { return PropertyOf(window, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER); }

struct Search {
    const Wayland& w;
    Proxy* found = nullptr;
};
void Global(void* data, Proxy* registry, std::uint32_t name, const char* interface, std::uint32_t) {
    auto* search = static_cast<Search*>(data);
    const wl::Interface* const kind = search->w.subcompositor;
    if (search->found != nullptr || std::string_view(interface) != kind->name) return;
    search->found = search->w.marshal(registry, 0, kind, 1, 0, name, kind->name, 1U, nullptr);
}
void GlobalRemove(void*, Proxy*, std::uint32_t) {}

// Kept for the life of the connection.
Proxy* Subcompositor(const Wayland& w, Proxy* display) {
    static Proxy* known_display = nullptr;
    static Proxy* known = nullptr;
    if (std::exchange(known_display, display) == display) return known;
    known = nullptr;
    wl::Queue* const queue = w.create_queue(display);
    Proxy* const wrapper = w.create_wrapper(display);
    if (queue == nullptr || wrapper == nullptr) return nullptr;
    w.set_queue(wrapper, queue);
    Search search{w};
    static void (*listener[])(void) = {
        reinterpret_cast<void (*)(void)>(&Global), reinterpret_cast<void (*)(void)>(&GlobalRemove)};
    Proxy* const registry = w.marshal(wrapper, 1, w.registry, w.version(wrapper), 0, nullptr);
    if (registry != nullptr) {
        w.add_listener(registry, listener, &search);
        w.roundtrip_queue(display, queue);
        w.Destroy(registry, -1);
    }
    w.destroy_wrapper(wrapper);
    // Neither it nor what it makes has events, so the queue it was made on is never read again.
    if (search.found != nullptr) w.set_queue(search.found, nullptr);
    w.destroy_queue(queue);
    known = search.found;
    return known;
}

// An empty popup at the owner's top-left, for a window to be shown on.
class Carrier {
public:
    explicit Carrier(SDL_Window* owner) {
        constexpr SDL_WindowFlags kLook =
            SDL_WINDOW_TOOLTIP | SDL_WINDOW_NOT_FOCUSABLE | SDL_WINDOW_TRANSPARENT | SDL_WINDOW_HIDDEN;
        const SDL_PropertiesID make = SDL_CreateProperties();
        SDL_SetPointerProperty(make, SDL_PROP_WINDOW_CREATE_PARENT_POINTER, owner);
        SDL_SetNumberProperty(make, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, static_cast<Sint64>(kLook));
        SDL_SetNumberProperty(make, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 1);
        SDL_SetNumberProperty(make, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, 1);
        SDL_SetNumberProperty(make, SDL_PROP_WINDOW_CREATE_X_NUMBER, 0);
        SDL_SetNumberProperty(make, SDL_PROP_WINDOW_CREATE_Y_NUMBER, 0);
        // Its place stays the owner's corner, even off the screen.
        SDL_SetBooleanProperty(make, SDL_PROP_WINDOW_CREATE_CONSTRAIN_POPUP_BOOLEAN, false);
        window_ = SDL_CreateWindowWithProperties(make);
        SDL_DestroyProperties(make);
        if (window_ == nullptr) return;
        SDL_ShowWindow(window_);
        fill_ = WaylandSubsurfaces::Open(window_, false);
        int width = 1, height = 1;
        SDL_GetWindowSizeInPixels(window_, &width, &height);
        const std::vector<std::uint32_t> clear(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
        Damage all;
        all.Add({0, 0, width, height});
        shown_ = fill_ != nullptr && fill_->Paint(clear.data(), width, height, static_cast<std::size_t>(width) * 4, all,
                                                  false) == PaintResult::kShown;
    }
    ~Carrier() {
        fill_.reset();
        if (window_ != nullptr) SDL_DestroyWindow(window_);
    }
    Carrier(const Carrier&) = delete;
    Carrier& operator=(const Carrier&) = delete;

    Proxy* surface() const { return shown_ ? SurfaceOf(window_) : nullptr; }

private:
    SDL_Window* window_ = nullptr;
    std::unique_ptr<WaylandSubsurfaces> fill_;
    bool shown_ = false;
};

struct Place {
    int x = 0, y = 0;
    bool operator==(const Place&) const = default;
};

struct Impl {
    const Wayland& w;
    Proxy* display;
    Proxy* subcompositor;
    SDL_Window* window;
    SDL_Window* owner;
    Proxy* surface;
    SDL_WindowID id;
    std::unique_ptr<Carrier> carrier = nullptr;
    // What it is shown on.
    Proxy* base = nullptr;
    Proxy* subsurface = nullptr;
    Place place = {};
    // Where the window system has it. A move counts there once its answer comes, in order with the pointer's events.
    Place applied = {};
    // Where it was at the pointer's last event.
    Place noted = {};
    struct Answer {
        Impl* self;
        Proxy* callback;
        Place place;
    };
    std::vector<std::unique_ptr<Answer>> answers = {};
    float pointer_x = 0, pointer_y = 0;
    bool in_use = true;

    ~Impl() {
        SDL_RemoveEventWatch(&Impl::Watch, this);
        for (const auto& answer : answers) w.Destroy(answer->callback, -1);
    }

    static bool SDLCALL Watch(void* data, SDL_Event* event) {
        auto& self = *static_cast<Impl*>(data);
        const auto note = [&](SDL_WindowID on, float x, float y) {
            if (on != self.id) return;
            self.pointer_x = x + static_cast<float>(self.applied.x);
            self.pointer_y = y + static_cast<float>(self.applied.y);
            self.noted = self.applied;
        };
        if (event->type == SDL_EVENT_MOUSE_MOTION) note(event->motion.windowID, event->motion.x, event->motion.y);
        // A button carries the last motion's position, which is out of date once the window has moved.
        const bool button = event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_BUTTON_UP;
        if (button && self.noted == self.applied) note(event->button.windowID, event->button.x, event->button.y);
        return true;
    }

    static void Done(void* data, Proxy* callback, std::uint32_t) {
        auto* const answer = static_cast<Answer*>(data);
        Impl& self = *answer->self;
        self.applied = answer->place;
        self.w.Destroy(callback, -1);
        std::erase_if(self.answers, [&](const auto& held) { return held.get() == answer; });
    }

    bool SticksOut() const {
        if ((SDL_GetWindowFlags(owner) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN)) != 0) return false;
        int width = 0, height = 0, across = 0, down = 0;
        SDL_GetWindowSize(window, &width, &height);
        SDL_GetWindowSize(owner, &across, &down);
        return place.x < 0 || place.y < 0 || place.x + width > across || place.y + height > down;
    }

    // A place, and being there at all, counts from the next commit of what it is on.
    void Settle() {
        const SurfaceCommits::Hold hold = WindowSurfaceCommits().ForCommit();
        w.marshal(subsurface, 1, nullptr, w.version(subsurface), 0, place.x, place.y);
        w.marshal(base, 6, nullptr, w.version(base), 0);
        static void (*listener[])(void) = {reinterpret_cast<void (*)(void)>(&Impl::Done)};
        if (Proxy* const callback = w.marshal(display, 0, w.callback, w.version(display), 0, nullptr)) {
            answers.push_back(std::make_unique<Answer>(Answer{this, callback, place}));
            w.add_listener(callback, listener, answers.back().get());
        }
        w.flush(display);
    }

    void Attach(bool on_popup) {
        if (on_popup && carrier == nullptr) carrier = std::make_unique<Carrier>(owner);
        Proxy* const popup = on_popup ? carrier->surface() : nullptr;
        if (subsurface != nullptr) w.Destroy(subsurface, 0);
        base = popup != nullptr ? popup : SurfaceOf(owner);
        subsurface = w.marshal(subcompositor, 1, w.subsurface, w.version(subcompositor), 0, nullptr, surface, base);
        if (subsurface == nullptr) return;
        // Presents show as they come, not with the commits of what it is on.
        w.marshal(subsurface, 5, nullptr, w.version(subsurface), 0);
        Settle();
        if (!on_popup) carrier.reset();
    }
};

class WaylandAttachedWindow final : public AttachedWindow {
public:
    explicit WaylandAttachedWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
    ~WaylandAttachedWindow() override { Hide(); }

    void Show(bool visible) override {
        Impl& s = *impl_;
        if (visible == (s.subsurface != nullptr)) return;
        if (!visible) return Hide();
        s.Attach(s.in_use || s.SticksOut());
    }
    void OwnerInUse(bool in_use) override {
        impl_->in_use = in_use;
        Settle();
    }
    void Settle() override {
        Impl& s = *impl_;
        if (s.subsurface == nullptr) return;
        const bool on_popup = s.in_use || s.SticksOut();
        if (on_popup == (s.carrier != nullptr) || SDL_GetMouseState(nullptr, nullptr) != 0) return;
        s.Attach(on_popup);
    }
    void Move(int x, int y) override {
        Impl& s = *impl_;
        if (std::exchange(s.place, Place{x, y}) == Place{x, y}) return;
        if (s.subsurface != nullptr) s.Settle();
    }
    int x() const override { return impl_->place.x; }
    int y() const override { return impl_->place.y; }
    void Pointer(float& x, float& y) const override { x = impl_->pointer_x, y = impl_->pointer_y; }

private:
    void Hide() {
        Impl& s = *impl_;
        if (s.subsurface == nullptr) return;
        s.w.Destroy(std::exchange(s.subsurface, nullptr), 0);
        s.carrier.reset();
        s.w.flush(s.display);
    }

    std::unique_ptr<Impl> impl_;
};

}  // namespace

bool AttachedWindow::Available(SDL_Window* owner) {
    const char* const driver = SDL_GetCurrentVideoDriver();
    if (owner == nullptr || driver == nullptr) return false;
    if (x11::Load() != nullptr) return true;
    if (std::string_view(driver) != "wayland") return false;
    const Wayland* const w = wl::Load();
    Proxy* const display = PropertyOf(owner, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER);
    return w != nullptr && display != nullptr && SurfaceOf(owner) != nullptr && Subcompositor(*w, display) != nullptr;
}

std::unique_ptr<AttachedWindow> AttachedWindow::Open(SDL_Window* window, SDL_Window* owner) {
    if (std::unique_ptr<AttachedWindow> made = OpenX11AttachedWindow(window, owner)) return made;
    if (window == nullptr || !Available(owner) || SurfaceOf(window) == nullptr) return nullptr;
    const Wayland& w = *wl::Load();
    Proxy* const display = PropertyOf(owner, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER);
    std::unique_ptr<Impl> impl(
        new Impl{w, display, Subcompositor(w, display), window, owner, SurfaceOf(window), SDL_GetWindowID(window)});
    SDL_AddEventWatch(&Impl::Watch, impl.get());
    return std::make_unique<WaylandAttachedWindow>(std::move(impl));
}

}  // namespace nightcap::graphics
