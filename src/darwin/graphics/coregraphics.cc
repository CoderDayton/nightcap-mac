// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/coregraphics.h"

#include <pwd.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <mutex>
#include <vector>

#include "appkit/ak.h"
#include "coretext/text.h"
#include "graphics/cg.h"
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

// Display N is NSScreen N-1 (NSScreenNumber); the backend lists the main display first, at the origin.
constexpr std::uint32_t kMainDisplay = 1;
constexpr Size kPixels = {1920, 1080};
// Games take NSScreen's width over CGDisplayScreenSize as the dpi that picks their UI layout,
// so every display reads as a desktop monitor at 96 dpi.
constexpr double kDesktopDpi = 96;

Point g_point_zero{};
Size g_size_zero{};
Rect g_rect_zero{};

std::atomic<bool> g_host_displays{false};

std::uint32_t main_display() { return kMainDisplay; }
Rect display_bounds(std::uint32_t display) {
    if (!g_host_displays.load(std::memory_order_relaxed)) return {{0, 0}, kPixels};
    const std::vector<appkit::Display> displays = ak::screen_displays();
    if (display < 1 || display > displays.size()) return display == kMainDisplay ? Rect{{0, 0}, kPixels} : Rect{};
    const appkit::Display& d = displays[display - 1];
    return {{d.x, d.y}, {d.width, d.height}};
}
Size display_screen_size(std::uint32_t display) {
    const std::vector<appkit::Display> displays = ak::screen_displays();
    if (displays.empty()) return {kPixels.width * 25.4 / kDesktopDpi, kPixels.height * 25.4 / kDesktopDpi};
    // NSScreenNumber is the screen's index plus one.
    const appkit::Display& d = display >= 1 && display <= displays.size() ? displays[display - 1] : displays.front();
    return {d.width * 25.4 / kDesktopDpi, d.height * 25.4 / kDesktopDpi};
}
std::uint32_t display_opengl_mask(std::uint32_t) { return 1; }
std::uint32_t display_service_port(std::uint32_t display) { return display == kMainDisplay ? kDisplayService : 0; }
bool display_is_main(std::uint32_t display) { return display == kMainDisplay; }
bool display_is_online(std::uint32_t display) {
    return display >= 1 && display <= std::max<std::size_t>(ak::screen_displays().size(), 1);
}
bool display_is_asleep(std::uint32_t) { return false; }
std::uint32_t display_mirrors(std::uint32_t) { return 0; }
// Displays never change, so a registered callback is never called.
int display_reconfiguration_callback(void*, void*) { return 0; }
// One object per display, as CFUUIDs are uniqued: Qt matches its screens by comparing these pointers.
Id display_create_uuid(std::uint32_t display) {
    static std::mutex mutex;
    static std::map<std::uint32_t, Id> made;
    const std::lock_guard lock(mutex);
    Id& uuid = made[display];
    if (uuid == nullptr) {
        std::uint8_t bytes[16] = {0x6e, 0x69, 0x67, 0x68, 0x74, 0x63, 0x61, 0x70, 0x2d, 0x64, 0x69, 0x73};
        std::memcpy(bytes + 12, &display, sizeof display);
        uuid = fnd::msg(fnd::cmsg(fnd::g_classes.uuid, "alloc"), "initWithUUIDBytes:", bytes);
    }
    // A Create call: the caller owns the reference it gets.
    return fnd::msg(uuid, "retain");
}
int online_displays(std::uint32_t max, std::uint32_t* displays, std::uint32_t* count) {
    const auto total = g_host_displays.load(std::memory_order_relaxed)
                           ? static_cast<std::uint32_t>(std::max<std::size_t>(ak::screen_displays().size(), 1))
                           : 1u;
    std::uint32_t n = 0;
    for (; displays != nullptr && n < max && n < total; ++n) displays[n] = n + 1;
    if (count != nullptr) *count = displays != nullptr ? n : total;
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
    } else {
        ak::take_warp_before_lock();
    }
    return 0;
}
int warp_cursor(Point point) {
    const bool locked = !g_mouse_associated.load(std::memory_order_relaxed);
    const bool centred = locked && ak::is_key_window_centre(point.x, point.y);
    const bool was_centred = centred ? g_lock_centered.exchange(true, std::memory_order_relaxed)
                                     : g_lock_centered.exchange(false, std::memory_order_relaxed);
    if (centred && !was_centred) ak::note_centre_warp(point.x, point.y);
    if (!locked && host_displays()) ak::note_warp_before_lock(point.x, point.y);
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
// Events are inert objects: they keep what the client sets, and posting drops them.
struct EventState {
    std::uint32_t type = 0;
    std::uint64_t flags = 0;
    Point location{};
    std::map<std::uint32_t, std::int64_t> integers;
    std::map<std::uint32_t, double> doubles;
};

fnd::Class g_event_class;
fnd::Class g_display_mode_class;

Id display_copy_mode(std::uint32_t display) {
    const std::vector<appkit::Display> displays = ak::screen_displays();
    if (display < 1 || display > std::max<std::size_t>(displays.size(), 1)) return nullptr;
    Id self = fnd::make_instance(g_display_mode_class);
    fnd::state_slot(self) = new double(display <= displays.size() ? displays[display - 1].refresh_hz : 60);
    return self;
}
double display_mode_refresh(Id mode) { return mode != nullptr ? *fnd::state<double>(mode) : 0; }
void display_mode_dealloc(Id self, objc::Sel) {
    delete fnd::state<double>(self);
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

// CGEventField.
constexpr std::uint32_t kClickState = 1, kButtonNumber = 3, kKeyCode = 9;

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

// Its location is the pointer's.
Id event_create(void*) {
    Id event = event_new(0);
    if (host_displays()) {
        const ak::Point pointer = ak::pointer_from_top_left();
        event_of(event).location = Point{pointer.x, pointer.y};
    }
    return event;
}
Id event_create_keyboard(void*, std::uint16_t key, bool down) {
    Id event = event_new(down ? 10 : 11);
    event_of(event).integers[kKeyCode] = key;
    return event;
}
Id event_create_mouse(void*, std::uint32_t type, Point position, std::uint32_t button) {
    Id event = event_new(type);
    event_of(event).location = position;
    event_of(event).integers[kButtonNumber] = button;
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
std::int64_t event_get_integer(Id event, std::uint32_t field) {
    if (event == nullptr) return 0;
    const auto found = event_of(event).integers.find(field);
    return found != event_of(event).integers.end() ? found->second : 0;
}
Point event_get_location(Id event) { return event != nullptr ? event_of(event).location : Point{}; }
// No event taps without a window server: NULL is CG's failure result.
void* event_tap_create_for_pid(int, std::uint32_t, std::uint32_t, std::uint64_t, void*, void*) { return nullptr; }
void event_tap_enable(void*, bool) {}

// kDisplayVendorIDUnknown and kDisplayProductIDGeneric.
std::uint32_t display_vendor(std::uint32_t) { return 0x756e6b6e; }
std::uint32_t display_model(std::uint32_t) { return 0x717; }
std::uint32_t display_serial(std::uint32_t) { return 0; }
int displays_with_rect(Rect rect, std::uint32_t max, std::uint32_t* displays, std::uint32_t* count) {
    const std::vector<appkit::Display> screens = ak::screen_displays();
    std::uint32_t hits = 0;
    for (std::uint32_t i = 0; i < screens.size(); ++i) {
        const appkit::Display& d = screens[i];
        const bool hit = rect.origin.x < d.x + d.width && rect.origin.y < d.y + d.height &&
                         rect.origin.x + rect.size.width > d.x && rect.origin.y + rect.size.height > d.y;
        if (!hit) continue;
        if (displays != nullptr && hits < max) displays[hits] = i + 1;
        ++hits;
    }
    if (count != nullptr) *count = displays != nullptr ? std::min(hits, max) : hits;
    return 0;
}
Id display_create_image_for_rect(std::uint32_t, Rect) { return nullptr; }

// Private WindowServer calls Qt uses to tag tool windows; there is no window server to tag.
int cgs_main_connection() { return 1; }

Id session_copy_current_dictionary() {
    const passwd* user = ::getpwuid(::getuid());
    return fnd::new_dictionary_from({
        {fnd::constant_string("kCGSSessionOnConsoleKey"), fnd::boolean_object(true)},
        {fnd::constant_string("kCGSessionLoginDoneKey"), fnd::boolean_object(true)},
        {fnd::constant_string("kCGSSessionUserIDKey"), fnd::number_integer(::getuid())},
        {fnd::constant_string("kCGSSessionUserNameKey"), fnd::string_utf8(user != nullptr ? user->pw_name : "")},
    });
}
int cgs_window_tags(int, int, const int*, int) { return 0; }

}  // namespace

Id cg::new_event(const MouseEvent& event, std::int64_t key) {
    Id made = event_new(event.type);
    EventState& state = event_of(made);
    state.flags = event.flags;
    state.location = {event.location.x, event.location.y};
    state.integers = {{kClickState, event.clicks}, {kButtonNumber, event.button}, {kKeyCode, key}};
    return made;
}

cg::MouseEvent cg::mouse_event(Id event) {
    const EventState& state = event_of(event);
    const auto field = [&](std::uint32_t key) {
        const auto it = state.integers.find(key);
        return it != state.integers.end() ? it->second : 0;
    };
    return {
        .type = state.type,
        .flags = state.flags,
        .location = {state.location.x, state.location.y},
        .button = field(kButtonNumber),
        .clicks = field(kClickState)};
}

loader::HostLibrary make_coregraphics() {
    ensure_foundation_defined();
    static std::once_flag once;
    std::call_once(once, [] {
        g_event_class =
            fnd::Builder("CGEvent", &objc::g_nsobject_class).ivar("_impl").method("dealloc", event_dealloc).finish();
        g_display_mode_class = fnd::Builder("CGDisplayMode", &objc::g_nsobject_class)
                                   .ivar("_impl")
                                   .method("dealloc", display_mode_dealloc)
                                   .finish();
    });
    loader::HostLibrary library{std::string(kCoreGraphicsInstallName)};
    static const double identity[6] = {1, 0, 0, 1, 0, 0};
    static Id srgb = fnd::constant_string("kCGColorSpaceSRGB");
    static Id black = fnd::constant_string("kCGColorBlack");
    static Id white = fnd::constant_string("kCGColorWhite");
    constexpr double kMax = std::numeric_limits<double>::max();
    static const double infinite[4] = {-kMax / 2, -kMax / 2, kMax, kMax};
    define(library, "_CGAffineTransformIdentity", const_cast<double*>(identity));
    define(library, "_CGRectInfinite", const_cast<double*>(infinite));
    define(library, "_kCGColorSpaceSRGB", &srgb);
    define(library, "_kCGColorBlack", &black);
    define(library, "_kCGColorWhite", &white);
    define(library, "_CGMainDisplayID", &main_display);
    define(library, "_CGDisplayBounds", &display_bounds);
    define(library, "_CGDisplayScreenSize", &display_screen_size);
    define(library, "_CGDisplayIDToOpenGLDisplayMask", &display_opengl_mask);
    define(library, "_CGDisplayIOServicePort", &display_service_port);
    define(library, "_CGGetOnlineDisplayList", &online_displays);
    define(library, "_CGDisplayIsOnline", &display_is_online);
    define(library, "_CGDisplayIsMain", &display_is_main);
    define(library, "_CGDisplayIsAsleep", &display_is_asleep);
    define(library, "_CGDisplayMirrorsDisplay", &display_mirrors);
    define(library, "_CGDisplayRegisterReconfigurationCallback", &display_reconfiguration_callback);
    define(library, "_CGDisplayRemoveReconfigurationCallback", &display_reconfiguration_callback);
    define(library, "_CGDisplayCopyDisplayMode", &display_copy_mode);
    define(library, "_CGDisplayModeGetRefreshRate", &display_mode_refresh);
    define(library, "_CGRectGetWidth", &rect_width);
    define(library, "_CGRectGetHeight", &rect_height);
    define(library, "_CGAssociateMouseAndMouseCursorPosition", &associate_mouse);
    define(library, "_CGWarpMouseCursorPosition", &warp_cursor);
    define(library, "_CGEventGetIntegerValueField", &event_get_integer);
    define(library, "_CGEventGetLocation", &event_get_location);
    define(library, "_CGEventTapCreateForPid", &event_tap_create_for_pid);
    define(library, "_CGEventTapEnable", &event_tap_enable);
    define(library, "_CGDisplayVendorNumber", &display_vendor);
    define(library, "_CGDisplayModelNumber", &display_model);
    define(library, "_CGDisplaySerialNumber", &display_serial);
    define(library, "_CGGetDisplaysWithRect", &displays_with_rect);
    define(library, "_CGDisplayCreateImageForRect", &display_create_image_for_rect);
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
    define(library, "_CGSMainConnectionID", &cgs_main_connection);
    define(library, "_CGSessionCopyCurrentDictionary", &session_copy_current_dictionary);
    define(library, "_CGSSetWindowTags", &cgs_window_tags);
    define(library, "_CGSClearWindowTags", &cgs_window_tags);
    define(library, "_CGPointZero", &g_point_zero);
    define(library, "_CGSizeZero", &g_size_zero);
    define(library, "_CGRectZero", &g_rect_zero);
    text::define_graphics_fonts(library);
    cg::define_geometry(library);
    cg::define_colors(library);
    cg::define_images(library);
    cg::define_contexts(library);
    return library;
}

loader::HostLibrary make_colorsync() {
    loader::HostLibrary library{"/System/Library/Frameworks/ColorSync.framework/Versions/A/ColorSync"};
    define(library, "_CGDisplayCreateUUIDFromDisplayID", &display_create_uuid);
    return library;
}

void use_host_displays(bool on) { g_host_displays.store(on, std::memory_order_relaxed); }
bool host_displays() { return g_host_displays.load(std::memory_order_relaxed); }
bool mouse_associated() { return g_mouse_associated.load(std::memory_order_relaxed); }
bool mouse_lock_centered() { return g_lock_centered.load(std::memory_order_relaxed); }
std::uint64_t mouse_place_warps() { return g_place_warps.load(std::memory_order_relaxed); }

}  // namespace nightcap::darwin
