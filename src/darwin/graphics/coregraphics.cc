// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/coregraphics.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <vector>

#include "appkit/ak.h"
#include "coretext/text.h"
#include "foundation/fnd.h"
#include "nightcap/darwin/iokit.h"
#include "registry.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using fnd::Id;

struct Point {
    double x, y;
};
struct Size {
    double width, height;
};
struct Rect {
    Point origin;
    Size size;
};

constexpr std::uint32_t kMainDisplay = 1;
constexpr Size kPixels = {1920, 1080};
// Games take NSScreen's width over CGDisplayScreenSize as the dpi that picks their UI layout,
// so every display reads as a desktop monitor at 96 dpi.
constexpr double kDesktopDpi = 96;

Point g_point_zero{};
Size g_size_zero{};
Rect g_rect_zero{};

std::uint32_t main_display() { return kMainDisplay; }
Rect display_bounds(std::uint32_t) { return {{0, 0}, kPixels}; }
Size display_screen_size(std::uint32_t display) {
    const std::vector<appkit::Display> displays = ak::screen_displays();
    if (displays.empty()) return {kPixels.width * 25.4 / kDesktopDpi, kPixels.height * 25.4 / kDesktopDpi};
    // NSScreenNumber is the screen's index plus one.
    const appkit::Display& d = display >= 1 && display <= displays.size() ? displays[display - 1] : displays.front();
    return {d.width * 25.4 / kDesktopDpi, d.height * 25.4 / kDesktopDpi};
}
std::uint32_t display_opengl_mask(std::uint32_t) { return 1; }
std::uint32_t display_service_port(std::uint32_t display) { return display == kMainDisplay ? kDisplayService : 0; }
int online_displays(std::uint32_t max, std::uint32_t* displays, std::uint32_t* count) {
    if (displays != nullptr && max > 0) displays[0] = kMainDisplay;
    if (count != nullptr) *count = 1;
    return 0;
}
double rect_width(Rect rect) { return rect.size.width < 0 ? -rect.size.width : rect.size.width; }
double rect_height(Rect rect) { return rect.size.height < 0 ? -rect.size.height : rect.size.height; }
std::atomic<bool> g_mouse_associated{true};
std::atomic<bool> g_lock_centered{false};
std::atomic<std::uint64_t> g_place_warps{0};
int associate_mouse(bool connected) {
    if (g_mouse_associated.exchange(connected, std::memory_order_relaxed) != connected) {
        std::fprintf(stderr, "  [input] client mouse lock %s\n", connected ? "off" : "on");
    }
    if (connected) {
        g_lock_centered.store(false, std::memory_order_relaxed);
        ak::clear_centre_warp();
    }
    return 0;
}
int warp_cursor(Point point) {
    const bool locked = !g_mouse_associated.load(std::memory_order_relaxed);
    const bool centred = locked && ak::is_key_window_centre(point.x, point.y);
    const bool was_centred = centred ? g_lock_centered.exchange(true, std::memory_order_relaxed)
                                     : g_lock_centered.exchange(false, std::memory_order_relaxed);
    if (centred && !was_centred) ak::note_centre_warp(point.x, point.y);
    if (locked && !centred) g_place_warps.fetch_add(1, std::memory_order_relaxed);
    static std::atomic<int> logged{-1};
    const int decision = locked ? (centred ? 1 : 0) : -1;
    if (locked && logged.exchange(decision, std::memory_order_relaxed) != decision) {
        if (const std::optional<ak::Point> centre = ak::key_window_centre()) {
            std::fprintf(stderr, "  [input] client warp to (%.1f, %.1f), window centre (%.1f, %.1f): %s\n", point.x,
                         point.y, centre->x, centre->y, centred ? "centre lock" : "lock in place");
        } else {
            std::fprintf(stderr, "  [input] client warp to (%.1f, %.1f) with no key window: lock in place\n", point.x,
                         point.y);
        }
    }
    if (!locked) logged.store(-1, std::memory_order_relaxed);
    return 0;
}
std::uint64_t color_type_id() { return 0x7001; }

// Events are inert objects: they keep what the client sets, and posting drops them.
struct EventState {
    std::uint32_t type = 0;
    std::uint64_t flags = 0;
    Point location{};
    std::map<std::uint32_t, std::int64_t> integers;
    std::map<std::uint32_t, double> doubles;
};

fnd::Class g_event_class;

EventState& event_of(Id self) { return *fnd::state<EventState>(self); }

Id event_new(std::uint32_t type) {
    Id self = fnd::make_instance(g_event_class);
    auto* state = new EventState;
    state->type = type;
    fnd::state_slot(self) = state;
    return self;
}

void event_dealloc(Id self, objc::Sel) {
    delete fnd::state<EventState>(self);
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

Id event_create(void*) { return event_new(0); }
Id event_create_keyboard(void*, std::uint16_t key, bool down) {
    Id event = event_new(down ? 10 : 11);
    event_of(event).integers[9] = key;
    return event;
}
Id event_create_mouse(void*, std::uint32_t type, Point position, std::uint32_t button) {
    Id event = event_new(type);
    event_of(event).location = position;
    event_of(event).integers[3] = button;
    return event;
}
Id event_create_scroll(void*, std::uint32_t, std::uint32_t, std::int32_t first, ...) {
    Id event = event_new(22);
    event_of(event).integers[11] = first;
    return event;
}
void event_post(std::uint32_t, Id) {}
void event_set_double(Id event, std::uint32_t field, double value) { event_of(event).doubles[field] = value; }
void event_set_integer(Id event, std::uint32_t field, std::int64_t value) { event_of(event).integers[field] = value; }
void event_set_flags(Id event, std::uint64_t flags) { event_of(event).flags = flags; }
void event_set_location(Id event, Point location) { event_of(event).location = location; }
void event_set_type(Id event, std::uint32_t type) { event_of(event).type = type; }
bool event_source_key_state(std::uint32_t, std::uint16_t) { return false; }

}  // namespace

loader::HostLibrary make_coregraphics() {
    ensure_foundation_defined();
    static std::once_flag once;
    std::call_once(once, [] {
        g_event_class =
            fnd::Builder("CGEvent", &objc::g_nsobject_class).ivar("_impl").method("dealloc", event_dealloc).finish();
    });
    loader::HostLibrary library{std::string(kCoreGraphicsInstallName)};
    define(library, "_CGMainDisplayID", &main_display);
    define(library, "_CGDisplayBounds", &display_bounds);
    define(library, "_CGDisplayScreenSize", &display_screen_size);
    define(library, "_CGDisplayIDToOpenGLDisplayMask", &display_opengl_mask);
    define(library, "_CGDisplayIOServicePort", &display_service_port);
    define(library, "_CGGetOnlineDisplayList", &online_displays);
    define(library, "_CGRectGetWidth", &rect_width);
    define(library, "_CGRectGetHeight", &rect_height);
    define(library, "_CGAssociateMouseAndMouseCursorPosition", &associate_mouse);
    define(library, "_CGWarpMouseCursorPosition", &warp_cursor);
    define(library, "_CGColorGetTypeID", &color_type_id);
    define(library, "_CGEventCreate", &event_create);
    define(library, "_CGEventCreateKeyboardEvent", &event_create_keyboard);
    define(library, "_CGEventCreateMouseEvent", &event_create_mouse);
    define(library, "_CGEventCreateScrollWheelEvent", &event_create_scroll);
    define(library, "_CGEventPost", &event_post);
    define(library, "_CGEventSetDoubleValueField", &event_set_double);
    define(library, "_CGEventSetIntegerValueField", &event_set_integer);
    define(library, "_CGEventSetFlags", &event_set_flags);
    define(library, "_CGEventSetLocation", &event_set_location);
    define(library, "_CGEventSetType", &event_set_type);
    define(library, "_CGEventSourceKeyState", &event_source_key_state);
    define(library, "_CGPointZero", &g_point_zero);
    define(library, "_CGSizeZero", &g_size_zero);
    define(library, "_CGRectZero", &g_rect_zero);
    text::define_graphics_fonts(library);
    return library;
}

bool mouse_associated() { return g_mouse_associated.load(std::memory_order_relaxed); }
bool mouse_lock_centered() { return g_lock_centered.load(std::memory_order_relaxed); }
std::uint64_t mouse_place_warps() { return g_place_warps.load(std::memory_order_relaxed); }

}  // namespace nightcap::darwin
