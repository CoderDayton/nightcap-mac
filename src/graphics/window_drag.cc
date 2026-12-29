// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/window_drag.h"

#include <SDL3/SDL_properties.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>

#include "wayland_client.h"
#include "x11_client.h"
#include "x11_window_drag.h"

namespace nightcap::graphics {
namespace {

using wl::Interface;
using wl::Proxy;

// Named so that no other app takes it.
constexpr const char* kType = "application/x-nightcap-window-drag";
constexpr std::uint32_t kMove = 2;

Proxy* WindowPointer(SDL_Window* window, const char* property) {
    return static_cast<Proxy*>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), property, nullptr));
}

template <typename F>
bool AnyWindow(F&& matches) {
    int count = 0;
    SDL_Window** const windows = SDL_GetWindows(&count);
    const bool found = windows != nullptr && std::any_of(windows, windows + count, matches);
    SDL_free(windows);
    return found;
}

SDL_WindowID WindowOf(Proxy* surface) {
    SDL_WindowID id = 0;
    AnyWindow([&](SDL_Window* window) {
        if (WindowPointer(window, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER) != surface) return false;
        id = SDL_GetWindowID(window);
        return true;
    });
    return id;
}

struct Drags {
    const wl::Wayland& w;
    Proxy* display = nullptr;
    wl::Queue* queue = nullptr;
    Proxy* wrapper = nullptr;
    Proxy* registry = nullptr;
    Proxy* compositor = nullptr;
    Proxy* shm = nullptr;
    Proxy* seat = nullptr;
    Proxy* pointer = nullptr;
    Proxy* manager = nullptr;

    Proxy* pressed_surface = nullptr;
    Proxy* under = nullptr;
    std::uint32_t press = 0;
    int held = 0;

    // Of the running drag.
    Proxy* device = nullptr;
    Proxy* source = nullptr;
    Proxy* icon = nullptr;
    Proxy* icon_buffer = nullptr;
    std::vector<Proxy*> offers;
    Proxy* offer = nullptr;
    std::uint32_t entered = 0;
    SDL_WindowID over = 0;
    double x = 0, y = 0;
    bool runs = false, ended = false, accept = true;
    std::vector<DragStep> steps;

    explicit Drags(const wl::Wayland& wayland) : w(wayland) {}
    Drags(const Drags&) = delete;
    Drags& operator=(const Drags&) = delete;
    ~Drags() {
        Finish();
        if (pointer != nullptr) w.Destroy(pointer, w.version(pointer) >= 3 ? 1 : -1);
        if (seat != nullptr) w.Destroy(seat, w.version(seat) >= 5 ? 3 : -1);
        for (Proxy* global : {manager, shm, compositor, registry}) {
            if (global != nullptr) w.Destroy(global, -1);
        }
        if (wrapper != nullptr) w.destroy_wrapper(wrapper);
        if (queue != nullptr) w.destroy_queue(queue);
        w.flush(display);
    }

    // Destroying the source is also how a drag is cancelled.
    void Finish() {
        for (Proxy* each : offers) w.Destroy(each, 2);
        offers.clear();
        if (device != nullptr) w.Destroy(device, w.version(device) >= 2 ? 2 : -1);
        if (source != nullptr) w.Destroy(source, 1);
        if (icon != nullptr) w.Destroy(icon, 0);
        if (icon_buffer != nullptr) w.Destroy(icon_buffer, 0);
        if (source != nullptr) w.flush(display);
        device = source = icon = icon_buffer = offer = nullptr;
        over = 0;
        runs = ended = false;
    }

    void Answer() {
        if (offer == nullptr) return;
        const std::uint32_t version = w.version(offer);
        w.marshal(offer, 0, nullptr, version, 0, entered, accept ? kType : nullptr);
        if (version >= 3) w.marshal(offer, 4, nullptr, version, 0, accept ? kMove : 0U, accept ? kMove : 0U);
    }

    void DropOffer(Proxy* gone) {
        if (gone == nullptr || std::erase(offers, gone) == 0) return;
        w.Destroy(gone, 2);
        if (offer == gone) offer = nullptr;
    }

    void MakeIcon(const DragIcon& picture) {
        const auto pixels = static_cast<std::size_t>(std::max(picture.width, 0)) *
                            static_cast<std::size_t>(std::max(picture.height, 0));
        if (pixels == 0 || picture.rgba.size() < pixels * 4) return;
        const wl::Pool shared = w.OpenPool(shm, pixels * 4);
        if (shared.pool == nullptr) return;
        auto* out = reinterpret_cast<std::uint32_t*>(shared.pixels);
        for (std::size_t i = 0; i < pixels; ++i) {
            const unsigned char* from = &picture.rgba[i * 4];
            const std::uint32_t alpha = from[3];
            const auto premultiplied = [alpha](std::uint32_t c) { return (c * alpha + 127) / 255; };
            out[i] = alpha << 24 | premultiplied(from[0]) << 16 | premultiplied(from[1]) << 8 | premultiplied(from[2]);
        }
        icon_buffer = w.MakeBuffer(shared.pool, 0, picture.width, picture.height, wl::kArgb8888);
        w.Destroy(shared.pool, 1);
        munmap(shared.pixels, pixels * 4);
        icon = w.marshal(compositor, 0, w.surface, w.version(compositor), 0, nullptr);
    }

    bool Start(const DragIcon& picture) {
        if (source != nullptr || held <= 0 || pressed_surface == nullptr) return false;
        const auto other = [&](SDL_Window* window) {
            constexpr SDL_WindowFlags kNoTarget =
                SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_POPUP_MENU | SDL_WINDOW_TOOLTIP;
            return (SDL_GetWindowFlags(window) & kNoTarget) == 0 &&
                   WindowPointer(window, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER) != pressed_surface;
        };
        if (WindowOf(pressed_surface) == 0 || !AnyWindow(other)) return false;
        static void (*device_events[])(void) = {
            reinterpret_cast<void (*)(void)>(&NewOffer), reinterpret_cast<void (*)(void)>(&Enter),
            reinterpret_cast<void (*)(void)>(&Leave),    reinterpret_cast<void (*)(void)>(&Motion),
            reinterpret_cast<void (*)(void)>(&Drop),     reinterpret_cast<void (*)(void)>(&Selection)};
        static void (*source_events[])(void) = {
            reinterpret_cast<void (*)(void)>(&Target),    reinterpret_cast<void (*)(void)>(&Send),
            reinterpret_cast<void (*)(void)>(&Cancelled), reinterpret_cast<void (*)(void)>(&Performed),
            reinterpret_cast<void (*)(void)>(&Finished),  reinterpret_cast<void (*)(void)>(&Action)};
        const std::uint32_t version = w.version(manager);
        device = w.marshal(manager, 1, w.data_device, version, 0, nullptr, seat);
        source = w.marshal(manager, 0, w.data_source, version, 0, nullptr);
        if (device == nullptr || source == nullptr || w.add_listener(device, device_events, this) != 0 ||
            w.add_listener(source, source_events, this) != 0) {
            Finish();
            return false;
        }
        accept = true;
        steps.clear();
        w.marshal(source, 0, nullptr, version, 0, kType);
        if (version >= 3) w.marshal(source, 2, nullptr, version, 0, kMove);
        MakeIcon(picture);
        w.marshal(device, 0, nullptr, version, 0, source, pressed_surface, icon, press);
        if (icon != nullptr) {
            const std::uint32_t surface = w.version(icon);
            w.marshal(icon, 1, nullptr, surface, 0, icon_buffer, -picture.hot_x, -picture.hot_y);
            w.marshal(icon, 2, nullptr, surface, 0, 0, 0, picture.width, picture.height);
            w.marshal(icon, 6, nullptr, surface, 0);
        }
        w.flush(display);
        return true;
    }

    void Add(DragStep::Kind kind) { steps.push_back({kind, over, x, y}); }

    static Drags& Of(void* data) { return *static_cast<Drags*>(data); }

    static void Global(void* data, Proxy* registry, std::uint32_t name, const char* interface, std::uint32_t version) {
        Drags& self = Of(data);
        const auto bind = [&](Proxy*& to, const Interface* kind, std::uint32_t most) {
            if (to != nullptr || std::string_view(interface) != kind->name) return;
            const std::uint32_t use = std::min(version, most);
            to = self.w.marshal(registry, 0, kind, use, 0, name, kind->name, use, nullptr);
        };
        // From version 5, a surface takes its offset in a request of its own.
        bind(self.compositor, self.w.compositor, 4);
        bind(self.shm, self.w.shm, 1);
        bind(self.seat, self.w.seat, 5);
        bind(self.manager, self.w.data_manager, 3);
    }
    static void GlobalRemove(void*, Proxy*, std::uint32_t) {}

    static void SeatKinds(void* data, Proxy* seat, std::uint32_t kinds) {
        Drags& self = Of(data);
        if ((kinds & 1) == 0 || self.pointer != nullptr) return;
        static void (*events[])(void) = {
            reinterpret_cast<void (*)(void)>(&PointerEnter),       reinterpret_cast<void (*)(void)>(&PointerLeave),
            reinterpret_cast<void (*)(void)>(&PointerMotion),      reinterpret_cast<void (*)(void)>(&PointerButton),
            reinterpret_cast<void (*)(void)>(&PointerAxis),        reinterpret_cast<void (*)(void)>(&PointerFrame),
            reinterpret_cast<void (*)(void)>(&PointerAxisSource),  reinterpret_cast<void (*)(void)>(&PointerAxisStop),
            reinterpret_cast<void (*)(void)>(&PointerAxisDiscrete)};
        self.pointer = self.w.marshal(seat, 0, self.w.pointer, self.w.version(seat), 0, nullptr);
        if (self.pointer != nullptr) self.w.add_listener(self.pointer, events, data);
    }
    static void SeatName(void*, Proxy*, const char*) {}

    static void PointerEnter(void* data, Proxy*, std::uint32_t, Proxy* surface, std::int32_t, std::int32_t) {
        Of(data).under = surface;
        Of(data).held = 0;
    }
    static void PointerLeave(void* data, Proxy*, std::uint32_t, Proxy*) {
        Drags& self = Of(data);
        self.under = nullptr;
        self.held = 0;
        self.runs = self.source != nullptr;
    }
    static void PointerMotion(void*, Proxy*, std::uint32_t, std::int32_t, std::int32_t) {}
    static void PointerButton(void* data, Proxy*, std::uint32_t serial, std::uint32_t, std::uint32_t,
                              std::uint32_t pressed) {
        Drags& self = Of(data);
        if (pressed != 0) {
            // The first press is the one the pointer is held by.
            if (self.held++ == 0) self.press = serial, self.pressed_surface = self.under;
            return;
        }
        self.held = std::max(0, self.held - 1);
        // Let go before the compositor took it, or it was refused.
        if (self.held == 0 && self.source != nullptr && !self.runs) self.ended = true;
    }
    static void PointerAxis(void*, Proxy*, std::uint32_t, std::uint32_t, std::int32_t) {}
    static void PointerFrame(void*, Proxy*) {}
    static void PointerAxisSource(void*, Proxy*, std::uint32_t) {}
    static void PointerAxisStop(void*, Proxy*, std::uint32_t, std::uint32_t) {}
    static void PointerAxisDiscrete(void*, Proxy*, std::uint32_t, std::int32_t) {}

    static void NewOffer(void* data, Proxy*, Proxy* fresh) { Of(data).offers.push_back(fresh); }
    static void Enter(void* data, Proxy*, std::uint32_t serial, Proxy* surface, std::int32_t x, std::int32_t y,
                      Proxy* offered) {
        Drags& self = Of(data);
        self.runs = true;
        self.offer = offered;
        self.entered = serial;
        self.over = surface != nullptr ? WindowOf(surface) : 0;
        self.x = x / 256.0, self.y = y / 256.0;
        self.Add(self.over != 0 ? DragStep::Kind::kOver : DragStep::Kind::kOutside);
        self.Answer();
    }
    static void Leave(void* data, Proxy*) {
        Drags& self = Of(data);
        self.DropOffer(self.offer);
        if (std::exchange(self.over, 0) != 0 && !self.ended) self.Add(DragStep::Kind::kOutside);
    }
    static void Motion(void* data, Proxy*, std::uint32_t, std::int32_t x, std::int32_t y) {
        Drags& self = Of(data);
        self.x = x / 256.0, self.y = y / 256.0;
        if (self.over == 0) return;
        // Only the last place matters.
        if (!self.steps.empty() && self.steps.back().kind == DragStep::Kind::kOver &&
            self.steps.back().window == self.over) {
            self.steps.pop_back();
        }
        self.Add(DragStep::Kind::kOver);
    }
    static void Drop(void* data, Proxy*) {
        Drags& self = Of(data);
        if (std::exchange(self.ended, true)) return;
        self.Add(self.over != 0 ? DragStep::Kind::kDropped : DragStep::Kind::kCancelled);
    }
    static void Selection(void* data, Proxy*, Proxy* offered) { Of(data).DropOffer(offered); }

    static void Target(void*, Proxy*, const char*) {}
    static void Send(void*, Proxy*, const char*, std::int32_t fd) { close(fd); }
    static void Cancelled(void* data, Proxy*) {
        Drags& self = Of(data);
        if (!std::exchange(self.ended, true)) self.Add(DragStep::Kind::kCancelled);
    }
    static void Performed(void*, Proxy*) {}
    static void Finished(void*, Proxy*) {}
    static void Action(void*, Proxy*, std::uint32_t) {}
};

std::unique_ptr<Drags> g_drags;
std::unique_ptr<X11WindowDrag> g_x11_drag;
bool g_unavailable = false;

std::unique_ptr<Drags> Open(SDL_Window* window) {
    const char* driver = SDL_GetCurrentVideoDriver();
    if (driver == nullptr || std::string_view(driver) != "wayland") return nullptr;
    const wl::Wayland* w = wl::Load();
    Proxy* display = WindowPointer(window, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER);
    if (w == nullptr || display == nullptr) return nullptr;
    auto drags = std::make_unique<Drags>(*w);
    drags->display = display;
    drags->queue = w->create_queue(display);
    drags->wrapper = w->create_wrapper(display);
    if (drags->queue == nullptr || drags->wrapper == nullptr) return nullptr;
    w->set_queue(drags->wrapper, drags->queue);
    drags->registry = w->marshal(drags->wrapper, 1, w->registry, w->version(drags->wrapper), 0, nullptr);
    static void (*globals[])(void) = {
        reinterpret_cast<void (*)(void)>(&Drags::Global), reinterpret_cast<void (*)(void)>(&Drags::GlobalRemove)};
    static void (*seat[])(void) = {
        reinterpret_cast<void (*)(void)>(&Drags::SeatKinds), reinterpret_cast<void (*)(void)>(&Drags::SeatName)};
    if (drags->registry == nullptr || w->add_listener(drags->registry, globals, drags.get()) != 0 ||
        w->roundtrip_queue(display, drags->queue) < 0) {
        return nullptr;
    }
    if (drags->compositor == nullptr || drags->shm == nullptr || drags->seat == nullptr || drags->manager == nullptr) {
        return nullptr;
    }
    if (w->add_listener(drags->seat, seat, drags.get()) != 0) return nullptr;
    w->flush(display);
    return drags;
}

// The toplevel of a window the button is held in, or null.
Proxy* HeldToplevel(SDL_Window* window) {
    if (g_drags == nullptr || window == nullptr) return nullptr;
    g_drags->w.dispatch_queue_pending(g_drags->display, g_drags->queue);
    Proxy* const surface = WindowPointer(window, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER);
    if (g_drags->held <= 0 || surface == nullptr || g_drags->pressed_surface != surface) return nullptr;
    return WindowPointer(window, SDL_PROP_WINDOW_WAYLAND_XDG_TOPLEVEL_POINTER);
}

}  // namespace

void WatchForWindowDrags(SDL_Window* any) {
    if (any == nullptr || g_drags != nullptr || g_x11_drag != nullptr || g_unavailable) return;
    if (x11::Load() != nullptr) {
        g_x11_drag = std::make_unique<X11WindowDrag>();
        return;
    }
    g_drags = Open(any);
    g_unavailable = g_drags == nullptr;
}

bool StartWindowDrag(const DragIcon& icon) {
    if (g_x11_drag != nullptr) return g_x11_drag->Start();
    return g_drags != nullptr && g_drags->Start(icon);
}
bool WindowDragStarted() {
    if (g_x11_drag != nullptr) return g_x11_drag->runs();
    return g_drags != nullptr && g_drags->source != nullptr;
}
bool WindowDragRuns() {
    if (g_x11_drag != nullptr) return g_x11_drag->runs();
    return g_drags != nullptr && g_drags->runs;
}

void AcceptWindowDrag(bool accept) {
    if (g_drags == nullptr || g_drags->source == nullptr || g_drags->accept == accept) return;
    g_drags->accept = accept;
    g_drags->Answer();
    g_drags->w.flush(g_drags->display);
}

std::vector<DragStep> TakeWindowDragSteps() {
    if (g_x11_drag != nullptr) return g_x11_drag->TakeSteps();
    if (g_drags == nullptr) return {};
    g_drags->w.dispatch_queue_pending(g_drags->display, g_drags->queue);
    std::vector<DragStep> steps = std::exchange(g_drags->steps, {});
    if (g_drags->ended) g_drags->Finish();
    return steps;
}

void CancelWindowDrag() {
    if (g_x11_drag != nullptr) return g_x11_drag->Cancel();
    if (g_drags == nullptr || g_drags->source == nullptr) return;
    const bool ran = g_drags->runs;
    g_drags->Finish();
    g_drags->steps.clear();
    if (ran) g_drags->steps.push_back({DragStep::Kind::kCancelled});
}

bool MoveWindowWithPointer(SDL_Window* window) {
    Proxy* const toplevel = HeldToplevel(window);
    if (toplevel == nullptr) return false;
    constexpr std::uint32_t kMoveRequest = 5;
    const wl::Wayland& w = g_drags->w;
    w.marshal(toplevel, kMoveRequest, nullptr, w.version(toplevel), 0, g_drags->seat, g_drags->press);
    w.flush(g_drags->display);
    return true;
}

bool ResizeWindowWithPointer(SDL_Window* window, int x, int y) {
    Proxy* const toplevel = HeldToplevel(window);
    if (toplevel == nullptr) return false;
    constexpr std::uint32_t kResizeRequest = 6, kTop = 1, kBottom = 2, kLeft = 4, kRight = 8;
    const std::uint32_t edges = (y < 0 ? kTop : y > 0 ? kBottom : 0) | (x < 0 ? kLeft : x > 0 ? kRight : 0);
    const wl::Wayland& w = g_drags->w;
    w.marshal(toplevel, kResizeRequest, nullptr, w.version(toplevel), 0, g_drags->seat, g_drags->press, edges);
    w.flush(g_drags->display);
    return true;
}

void CloseWindowDrags() {
    g_drags.reset();
    g_x11_drag.reset();
    g_unavailable = false;
}

}  // namespace nightcap::graphics
