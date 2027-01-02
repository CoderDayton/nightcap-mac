// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSApplication, NSEvent and the event pump between the backend and AppKit.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ak.h"
#include "ak_menu_names.h"
#include "ak_qt.h"
#include "ak_title_row.h"
#include "keyboard.h"
#include "graphics/cg.h"
#include "graphics/metal.h"
#include "libsystem/images.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/perf/trace.h"
#include "nightcap/graphics/pacing.h"
#include "nightcap/platform/mac_keys.h"

namespace nightcap::darwin::ak {

namespace {

constexpr std::int64_t kLeftDown = 1, kLeftUp = 2, kRightDown = 3, kRightUp = 4, kMoved = 5, kLeftDrag = 6,
                       kRightDrag = 7;
constexpr std::int64_t kKeyDown = 10, kKeyUp = 11, kFlags = 12, kScroll = 22, kOtherDown = 25, kOtherUp = 26,
                       kOtherDrag = 27;

Id g_app = nullptr;
Id g_current_event = nullptr;
bool g_launched = false;
bool g_stop = false;
bool g_terminating = false;
// Set once anything asks the app to quit; read from crash handlers.
std::atomic<bool> g_quit_asked{false};
std::atomic<bool> g_refit_asked{false};
// Main thread only: pumps left before the windows' sizes are shown again.
int g_refit_left = 0;
bool g_window_closed = false;
constexpr std::int64_t kTerminateNow = 1, kTerminateLater = 2;
constexpr std::chrono::seconds kTerminateReplyWait{10};
std::optional<std::chrono::steady_clock::time_point> g_terminate_reply_due;
bool g_active = false;
bool g_ever_active = false;
bool g_focus_changed = false;
bool g_resign_owed = false;
Id g_drag_targets[3] = {};

Id* drag_slot(std::int64_t type) {
    if (type == kLeftDown || type == kLeftUp || type == kLeftDrag) return &g_drag_targets[0];
    if (type == kRightDown || type == kRightUp || type == kRightDrag) return &g_drag_targets[1];
    if (type == kOtherDown || type == kOtherUp || type == kOtherDrag) return &g_drag_targets[2];
    return nullptr;
}
std::vector<Id> g_posted;
// Studio's undelivered input. A handler that waits, as a drag does, gets what followed its own event from here.
std::deque<appkit::RawEvent> g_waiting;
std::atomic<OpenUrlSource> g_url_source{nullptr};
std::atomic<OpenUrlSource> g_file_source{nullptr};
std::atomic<OpenedLinkObserver> g_link_observer{nullptr};
std::mutex g_own_links_lock;
std::vector<std::pair<std::string, std::string>> g_own_links;

struct Monitor {
    std::uint64_t mask;
    const void* block;
};
std::map<Id, Monitor>& monitors() {
    static std::map<Id, Monitor> table;
    return table;
}

// ---- NSEvent.

double content_height(Id window) {
    const State& s = S(window);
    if (s.content_view != nullptr) return S(s.content_view).frame.size.height;
    return s.frame.size.height;
}

Id make_event(std::int64_t type, Id window, Point location) {
    Id event = make_instance(objc::class_named("NSEvent"));
    set_number_prop(event, "type", static_cast<double>(type));
    set_object_prop(event, "window", window);
    slot(event, "locationInWindow").v[0] = location.x;
    slot(event, "locationInWindow").v[1] = location.y;
    set_number_prop(event, "windowNumber", window != nullptr ? static_cast<double>(S(window).number) : 0);
    return event;
}

struct Selectors {
    std::int64_t type;
    const char* selector;
};
const Selectors kMouseSelectors[] = {
    {kLeftDown, "mouseDown:"},          {kLeftUp, "mouseUp:"},           {kRightDown, "rightMouseDown:"},
    {kRightUp, "rightMouseUp:"},        {kMoved, "mouseMoved:"},         {kLeftDrag, "mouseDragged:"},
    {kRightDrag, "rightMouseDragged:"}, {kOtherDown, "otherMouseDown:"}, {kOtherUp, "otherMouseUp:"},
    {kOtherDrag, "otherMouseDragged:"}, {kKeyDown, "keyDown:"},          {kKeyUp, "keyUp:"},
    {kFlags, "flagsChanged:"},          {kScroll, "scrollWheel:"},
};

const char* selector_for(std::int64_t type) {
    for (const Selectors& s : kMouseSelectors) {
        if (s.type == type) return s.selector;
    }
    return nullptr;
}

// NIGHTCAP_INPUT_TRACE=1 (or NIGHTCAP_TRACE_ALL) logs key and button events and the view each one reaches.
// Read once; off, it costs one test of a static.
bool input_trace() {
    static const bool on = [] {
        for (const char* name : {"NIGHTCAP_INPUT_TRACE", "NIGHTCAP_TRACE_ALL"}) {
            const char* value = std::getenv(name);
            if (value != nullptr && value[0] != '\0' && std::string_view(value) != "0") return true;
        }
        return false;
    }();
    return on;
}

constexpr std::uint64_t kTrackingMouseMoved = 0x02, kTrackingInVisibleRect = 0x200;

// Whether a message sent to `target` passes `object` on its way up.
bool on_responder_chain(Id target, Id window, Id object) {
    for (Id view = target; view != nullptr; view = S(view).superview) {
        if (view == object) return true;
    }
    return object == window;
}

// Whether `at`, in window coordinates, is in one of `view`'s tracking areas.
bool in_area(Id view, Id area, Point at) {
    if ((static_cast<std::uint64_t>(number_prop(area, "options")) & kTrackingInVisibleRect) != 0) return true;
    const Point local = msg<Point, Point, Id>(view, "convertPoint:fromView:", at, nullptr);
    const Slot& rect = slot(area, "rect");
    return local.x >= rect.v[0] && local.y >= rect.v[1] && local.x < rect.v[0] + rect.v[2] &&
           local.y < rect.v[1] + rect.v[3];
}

// Areas that ask for moves get them at their owner: Qt's views leave -mouseMoved: to a helper object. Owners on
// the responder chain already have the move. A handler may change the areas or take the view out of its window, so
// `target` must be retained and the rest is held here.
void track_move(Id window, Id target, Point at, Id event) {
    Id view = objc::retain(target);
    while (view != nullptr) {
        const std::vector<Id> areas = S(view).tracking_areas;
        for (Id area : areas) objc::retain(area);
        for (Id area : areas) {
            if (!std::ranges::contains(S(view).tracking_areas, area)) continue;
            const auto options = static_cast<std::uint64_t>(number_prop(area, "options"));
            if ((options & kTrackingMouseMoved) == 0) continue;
            Id owner = link_prop(area, "owner");
            if (owner == nullptr || on_responder_chain(target, window, owner) || !responds(owner, "mouseMoved:"))
                continue;
            if (!in_area(view, area, at)) continue;
            msg<void>(owner, "mouseMoved:", event);
        }
        for (Id area : areas) objc::release(area);
        Id parent = S(view).superview;
        if (parent != nullptr) objc::retain(parent);
        objc::release(view);
        view = parent;
    }
}

// The view under the pointer and the area last asked for its cursor. Only compared, never used: the area may be gone.
Id g_cursor_view = nullptr, g_cursor_area = nullptr;

// The nearest area around the pointer that sets a cursor: `target`'s, or one of the views it is in.
Id cursor_area(Id target, Point at) {
    constexpr std::uint64_t kTrackingCursorUpdate = 0x04;
    for (Id view = target; view != nullptr; view = S(view).superview) {
        for (Id area : S(view).tracking_areas) {
            const auto options = static_cast<std::uint64_t>(number_prop(area, "options"));
            if ((options & kTrackingCursorUpdate) != 0 && in_area(view, area, at)) return area;
        }
    }
    return nullptr;
}

// A view the pointer comes over is asked for its cursor, or it keeps the last one's: Studio's 3D view showed the resize
// arrow past the edge that can be dragged.
void ask_for_cursor(Id window, Id target, Point at) {
    constexpr std::int64_t kCursorUpdate = 17;
    if (!host_displays()) return;
    Id area = cursor_area(target, at);
    const bool same_view = std::exchange(g_cursor_view, target) == target;
    const bool same_area = std::exchange(g_cursor_area, area) == area;
    if (area == nullptr || (same_view && same_area)) return;
    Id owner = link_prop(area, "owner");
    if (owner == nullptr || !responds(owner, "cursorUpdate:")) return;
    Id event = make_event(kCursorUpdate, window, at);
    set_object_prop(event, "trackingArea", area);
    msg<void>(owner, "cursorUpdate:", event);
    objc::release(event);
}

bool is_qt_view(Id view) {
    Class qt_view = objc::class_named("QNSView");
    return qt_view != nullptr && objc::class_inherits(objc::class_of(view), qt_view);
}

// Studio covers the empty parts of its title bar with a view that keeps their presses for dragging the window, and its
// menus close only on a press Qt hears of. The Qt view around `target`, or `target`.
Id menu_closing_view(Id window, Id target) {
    if (is_qt_view(target) || !menu_is_open_over(window)) return target;
    for (Id view = S(target).superview; view != nullptr; view = S(view).superview) {
        if (is_qt_view(view)) return view;
    }
    return target;
}

// Qt's -mouseDown: drops a click that closes a menu, as on a Mac. Its -otherMouseDown: takes any button and passes the
// click on to what is under it, as Linux apps do. Control-clicks stay with -mouseDown:, which makes them right clicks.
bool click_passes_menu(Id target, Id event) {
    constexpr std::uint64_t kControlFlag = 1U << 18;
    return is_qt_view(target) &&
           (static_cast<std::uint64_t>(number_prop(event, "modifierFlags")) & kControlFlag) == 0 && qt_menu_is_open();
}

void window_send_event(Id window, Sel, Id event) {
    const auto type = static_cast<std::int64_t>(number_prop(event, "type"));
    const char* selector = selector_for(type);
    if (selector == nullptr) return;
    State& s = S(window);
    Id target = nullptr;
    if (type == kKeyDown || type == kKeyUp || type == kFlags) {
        target = s.first_responder != nullptr ? s.first_responder : window;
    } else if (s.content_view != nullptr) {
        const Point at = Point{slot(event, "locationInWindow").v[0], slot(event, "locationInWindow").v[1]};
        // Through -hitTest:, which views like Studio's title bar overlay override to let clicks through.
        target = msg<Id, Point>(s.content_view, "hitTest:", at);
        if (target == nullptr) target = s.content_view;
        if (type == kLeftDown) target = menu_closing_view(window, target);
        Id* held = drag_slot(type);
        if (type == kLeftDown || type == kRightDown || type == kOtherDown) {
            *held = target;
            if (msg<signed char>(target, "acceptsFirstResponder") != 0)
                msg<signed char>(window, "makeFirstResponder:", target);
        } else if (held != nullptr && *held != nullptr) {
            target = *held;
            if (type == kLeftUp || type == kRightUp || type == kOtherUp) *held = nullptr;
        }
        note_pointer_view(target);
        if (type == kLeftDown && click_passes_menu(target, event)) selector = "otherMouseDown:";
    }
    if (input_trace() && type != kMoved && type != kLeftDrag && type != kRightDrag && type != kOtherDrag) {
        std::fprintf(stderr, "[nightcap] input %s -> %s\n", selector,
                     target != nullptr ? objc::class_name_of(objc::class_of(target)) : "nobody");
    }
    if (target == nullptr) return;
    if (type != kMoved) {
        objc::send<void>(target, objc::sel_register(selector), event);
        return;
    }
    objc::retain(target);
    const Point at{slot(event, "locationInWindow").v[0], slot(event, "locationInWindow").v[1]};
    ask_for_cursor(window, target, at);
    objc::send<void>(target, objc::sel_register(selector), event);
    track_move(window, target, at, event);
    objc::release(target);
}

void dispatch_event(Id event) {
    for (auto& [token, monitor] : monitors()) {
        if (monitor.mask != 0 && (monitor.mask >> static_cast<std::uint64_t>(number_prop(event, "type")) & 1) == 0)
            continue;
        event = call_block<Id>(monitor.block, event);
        if (event == nullptr) return;
    }
    set_current_event(event);
    if (Id window = object_prop(event, "window")) {
        msg<void>(window, "sendEvent:", event);
    } else if (Id key = key_window()) {
        msg<void>(key, "sendEvent:", event);
    }
}

void app_send_event(Id, Sel, Id event) {
    void* pool = objc::pool_push();
    dispatch_event(event);
    objc::pool_pop(pool);
}

struct PointerState {
    double x = 0, y = 0;
    double carry_x = 0, carry_y = 0;
};
PointerState g_pointer;
std::mutex g_warp_lock;
double g_warp_x = 0, g_warp_y = 0;
std::optional<Point> g_warp_before_lock;

constexpr std::uint64_t kTrackingEnteredAndExited = 0x01;
constexpr std::int64_t kEntered = 8, kExited = 9;

void cross_view(Id view, Id window, bool entered) {
    const std::vector<Id> areas = S(view).tracking_areas;
    for (Id area : areas) {
        if ((static_cast<std::uint64_t>(number_prop(area, "options")) & kTrackingEnteredAndExited) == 0) continue;
        Id owner = link_prop(area, "owner");
        const char* selector = entered ? "mouseEntered:" : "mouseExited:";
        if (owner == nullptr || !responds(owner, selector)) continue;
        perf::TraceScope trace(perf::ActiveProfileTrace(), entered ? "tell view enter" : "tell view leave", "pointer");
        trace.Arg("window", S(window).backend_id);
        trace.Arg("view", static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(view)));
        trace.Arg("x", static_cast<std::int64_t>(g_pointer.x));
        trace.Arg("y", static_cast<std::int64_t>(g_pointer.y));
        Id event =
            make_event(entered ? kEntered : kExited, window, Point{g_pointer.x, content_height(window) - g_pointer.y});
        set_object_prop(event, "trackingArea", area);
        msg<void>(owner, selector, event);
        objc::release(event);
    }
    const std::vector<Id> subviews = S(view).subviews;
    for (Id sub : subviews) cross_view(sub, window, entered);
}

std::optional<bool> g_client_inside;
bool g_pointer_inside = true;
// NSEvent.pressedMouseButtons: bit n is button n (left, right, middle, ...).
std::uint64_t g_pressed_buttons = 0;

struct WindowDrag {
    Id window;
    Point grab;  // the pointer, from the frame's origin
};
std::optional<WindowDrag> g_window_drag;

Point mouse_location_class(Class, Sel) {
    const Point pointer = pointer_from_top_left();
    return Point{pointer.x, screen_height() - pointer.y};
}

// As on macOS, the client gets the window's moves instead of the drag events, and then the release.
bool follow_window_drag(std::int64_t type) {
    if (!g_window_drag) return false;
    if (type == kLeftDrag) {
        const Point at = mouse_location_class(nullptr, nullptr);
        const WindowDrag drag = *g_window_drag;
        if (move_popup(drag.window, Point{at.x - drag.grab.x, at.y - drag.grab.y})) return true;
    }
    if (type == kLeftDrag || type == kLeftUp || type == kMoved) g_window_drag.reset();
    return false;
}

// The window system draws no edges on a window without a frame, so they are ours, as they are the system's on a Mac.
struct Edges {
    int x = 0, y = 0;  // -1 left or bottom, 1 right or top, 0 neither
    explicit operator bool() const { return x != 0 || y != 0; }
};
struct EdgeDrag {
    Id window;
    Edges edges;
    Rect from;
    Point pressed;
    bool by_desktop = false;
};
std::optional<EdgeDrag> g_edge_drag;
bool g_on_edge = false;

Edges edges_at(Id window, Point at) {
    constexpr double kBand = 5, kCorner = 14;
    if (!has_edges(window)) return {};
    const Rect& frame = S(window).frame;
    const double left = at.x - frame.origin.x, right = frame.size.width - left;
    const double bottom = at.y - frame.origin.y, top = frame.size.height - bottom;
    if (std::min({left, right, bottom, top}) < 0 || std::min({left, right, bottom, top}) > kBand) return {};
    return {left <= kCorner ? -1 : right <= kCorner ? 1 : 0, bottom <= kCorner ? -1 : top <= kCorner ? 1 : 0};
}

Rect dragged_frame(const EdgeDrag& drag, Point at) {
    const Slot least = slot(drag.window, "contentMinSize"), most = slot(drag.window, "contentMaxSize");
    const auto side = [](double size, double low, double high) {
        constexpr double kLeast = 40;
        return std::max(high > 0 ? std::min(size, high) : size, std::max(low, kLeast));
    };
    Rect to = drag.from;
    if (drag.edges.x != 0)
        to.size.width = side(drag.from.size.width + drag.edges.x * (at.x - drag.pressed.x), least.v[0], most.v[0]);
    if (drag.edges.y != 0)
        to.size.height = side(drag.from.size.height + drag.edges.y * (at.y - drag.pressed.y), least.v[1], most.v[1]);
    if (drag.edges.x < 0) to.origin.x -= to.size.width - drag.from.size.width;
    if (drag.edges.y < 0) to.origin.y -= to.size.height - drag.from.size.height;
    return to;
}

// Takes the presses and moves that belong to a window's edges.
bool follow_edges(Id window, std::int64_t type) {
    if (!host_displays()) return false;
    const Point at = mouse_location_class(nullptr, nullptr);
    if (g_edge_drag) {
        const EdgeDrag drag = *g_edge_drag;
        if (type == kLeftDrag && drag.by_desktop) return true;
        if (type == kLeftDrag && has_edges(drag.window)) {
            set_dragged_frame(drag.window, dragged_frame(drag, at));
            return true;
        }
        if (type == kLeftDrag || type == kLeftUp || type == kMoved) g_edge_drag.reset();
        return type == kLeftUp;
    }
    if (type != kMoved && type != kLeftDown) return false;
    const bool taken = S(window).own_title_bar && (!mouse_associated() || menu_is_open_over(window));
    const Edges edges = taken ? Edges{} : edges_at(window, at);
    if (std::exchange(g_on_edge, static_cast<bool>(edges)) && !edges) g_cursor_view = nullptr;
    if (!edges) return false;
    if (type == kLeftDown) {
        const bool by_desktop =
            S(window).own_title_bar && appkit_backend().start_resize(S(window).backend_id, edges.x, -edges.y);
        g_edge_drag = EdgeDrag{window, edges, S(window).frame, at, by_desktop};
    }
    constexpr int kLeftRight = 5, kUpDown = 6, kRising = 7, kFalling = 8;
    const int shape = edges.y == 0 ? kLeftRight : edges.x == 0 ? kUpDown : edges.x == edges.y ? kRising : kFalling;
    appkit_backend().set_cursor(shape, nullptr, 0, 0, 0, 0);
    return true;
}

struct TitleDrag {
    Id window;
    Rect from;
    Point pressed;
    enum class By : std::uint8_t { kNothingYet, kDesktop, kUs, kIgnored } by = By::kNothingYet;
};
std::optional<TitleDrag> g_title_drag;

// From the desktop: a dragged window moves under the pointer, so a place inside it would lag behind.
Point desktop_pointer() {
    double x = 0, y = 0;
    appkit_backend().mouse_position(x, y);
    return Point{x, screen_height() - y};
}

bool follow_title_drag(std::int64_t type) {
    using By = TitleDrag::By;
    if (!g_title_drag) return false;
    TitleDrag& drag = *g_title_drag;
    if (type != kLeftDrag) {
        if (type == kLeftUp || type == kMoved) g_title_drag.reset();
        return type == kLeftUp;
    }
    if (!is_open(drag.window)) return true;
    const Point at = desktop_pointer();
    const double x = at.x - drag.pressed.x, y = at.y - drag.pressed.y;
    constexpr double kStarts = 4;
    if (drag.by == By::kNothingYet && std::hypot(x, y) >= kStarts) {
        const State& s = S(drag.window);
        drag.by = appkit_backend().start_move(s.backend_id)  ? By::kDesktop
                  : appkit_backend().maximized(s.backend_id) ? By::kIgnored
                                                             : By::kUs;
    }
    if (drag.by == By::kUs) {
        const Point& from = drag.from.origin;
        set_dragged_frame(drag.window, rect_of(from.x + x, from.y + y, drag.from.size.width, drag.from.size.height));
    }
    return true;
}

bool follow_title_buttons_press(Id window, std::int64_t type) {
    const double x = g_pointer.x, y = g_pointer.y;
    if ((type == kMoved || type == kLeftDrag) && mouse_associated()) hover_title_buttons(window, x, y);
    if (type == kLeftDown) return !menu_is_open_over(window) && press_title_button(window, x, y);
    if (type == kLeftUp) return release_title_button(x, y);
    return type == kLeftDrag && title_button_is_held();
}

Point window_mouse_location(Id window, Sel) {
    const Point screen = mouse_location_class(nullptr, nullptr);
    const Rect& f = S(window).frame;
    return Point{screen.x - f.origin.x, screen.y - f.origin.y};
}

// A crossing brings no position, and the last one counts from the window the pointer left.
void place_pointer_in(Id window) {
    if (window == nullptr || !host_displays() || !mouse_associated()) return;
    const Point at = window_mouse_location(window, nullptr);
    g_pointer.x = at.x, g_pointer.y = content_height(window) - at.y;
}

void deliver_crossing(Id window, bool entered) {
    if (window == nullptr || S(window).content_view == nullptr) return;
    g_client_inside = entered;
    if (!entered) note_pointer_view(nullptr), hover_title_buttons(nullptr, 0, 0), g_cursor_view = nullptr;
    cross_view(S(window).content_view, window, entered);
}

void follow_refit() {
    if (g_refit_left > 0) {
        if (--g_refit_left == 0) refit_open_windows(0);
        return;
    }
    if (!g_refit_asked.load(std::memory_order_relaxed) || !g_refit_asked.exchange(false, std::memory_order_relaxed)) {
        return;
    }
    refit_open_windows(1);
    g_refit_left = appkit::kRefitPumps;
}

void follow_lock_crossing() {
    Id window = key_window();
    if (window == nullptr || S(window).content_view == nullptr) return;
    if (mouse_associated() && g_client_inside == true && !g_pointer_inside) {
        deliver_crossing(window, false);
    }
}

// As the Edit menu's Paste does: the first responder, or the nearest view above it, that can paste gets it.
void send_paste(Id window) {
    if (window == nullptr) return;
    for (Id target = S(window).first_responder; target != nullptr && target != window; target = S(target).superview) {
        if (responds(target, "paste:")) return msg<void>(target, "paste:", nullptr);
    }
}

bool typing(appkit::EventKind kind) {
    using appkit::EventKind;
    return kind == EventKind::kKeyDown || kind == EventKind::kTextInput || kind == EventKind::kTextEditing;
}

std::atomic<std::uint32_t> g_modifier_flags{0};

DragInput drag_input(std::int64_t type, std::uint32_t key, Point at) {
    using enum DragInput::Kind;
    constexpr std::uint32_t kEscapeKey = 53;
    switch (type) {
    case kMoved: return {kHover, at};
    case kLeftDrag:
    case kRightDrag:
    case kOtherDrag: return {kMove, at};
    case kLeftDown:
    case kRightDown:
    case kOtherDown: return {kDown, at};
    case kLeftUp:
    case kRightUp:
    case kOtherUp: return {kUp, at};
    case ak::kKeyDown: return {key == kEscapeKey ? kEscape : DragInput::Kind::kKeyDown, at};
    case ak::kFlags: return {DragInput::Kind::kFlags, at};
    default: return {kOther, at};
    }
}

// Qt takes any scroll that isn't precise for a whole wheel notch. SDL counts all scrolling in notches: a wheel moves by
// whole 120ths of one, a touchpad by a tenth of its pixels.
class PreciseScroll {
public:
    // The whole pixels to scroll by, or nothing for a plain wheel's notches.
    std::optional<Point> pixels(double x, double y) {
        const auto now = std::chrono::steady_clock::now();
        if (!steps_of(120, x) || !steps_of(120, y)) touched_until_ = now + kSameTouch;
        const bool touch = now < touched_until_;
        if (!touch && steps_of(1, x) && steps_of(1, y)) return std::nullopt;
        const double scale = touch ? kTouchPixels : kNotchPixels;
        left_.x += x * scale, left_.y += y * scale;
        const Point whole{std::trunc(left_.x), std::trunc(left_.y)};
        left_.x -= whole.x, left_.y -= whole.y;
        return whole;
    }

private:
    static bool steps_of(double notch, double delta) {
        return std::abs(delta * notch - std::round(delta * notch)) < 1e-3;
    }

    static constexpr std::chrono::milliseconds kSameTouch{200};
    // Qt turns a pixel into 2 of a notch's 120 units.
    static constexpr double kTouchPixels = 10, kNotchPixels = 60;
    std::chrono::steady_clock::time_point touched_until_{};
    Point left_{0, 0};
};
PreciseScroll g_scroll;

// The event's name in a --profile trace, or null for one the trace leaves out.
const char* pointer_trace_name(appkit::EventKind kind) {
    using appkit::EventKind;
    switch (kind) {
    case EventKind::kMouseDown: return "mouse down";
    case EventKind::kMouseUp: return "mouse up";
    case EventKind::kMouseMoved: return "mouse move";
    case EventKind::kMouseDragged: return "mouse drag";
    case EventKind::kMouseEntered: return "pointer enter";
    case EventKind::kMouseExited: return "pointer leave";
    default: return nullptr;
    }
}

MenuNameClicks g_name_clicks;
struct HeldRepeat {
    MenuNameClicks::Spot at;
    MenuNameClicks::Time until;
};
std::optional<HeldRepeat> g_held_repeat;

void follow_name_click(std::int64_t type, Id window, double x, double y) {
    if (!host_displays() || g_held_repeat) return;
    switch (type) {
    case kMoved:
    case kLeftDrag: g_name_clicks.pointer_at({window, x, y}); break;
    case kLeftDown: g_name_clicks.pressed({window, x, y}, menu_is_open_over(window)); break;
    case kLeftUp: g_name_clicks.released(std::chrono::steady_clock::now()); break;
    default: g_name_clicks.forget(); break;
    }
}

void convert_raw(const appkit::RawEvent& raw, Id app) {
    using appkit::EventKind;
    if (raw.kind >= EventKind::kMouseDown && raw.kind <= EventKind::kFlagsChanged)
        g_modifier_flags.store(platform::WithoutKeySides(raw.modifiers), std::memory_order_relaxed);
    if (input_trace() && raw.kind != EventKind::kMouseMoved && raw.kind != EventKind::kMouseDragged) {
        std::fprintf(stderr,
                     "[nightcap] input raw kind=%d button=%d key=%u mods=%#x relative=%d at=%.0f,%.0f window=%d\n",
                     static_cast<int>(raw.kind), raw.button, raw.key, raw.modifiers, raw.relative ? 1 : 0, raw.x, raw.y,
                     raw.window);
    }
    const char* traced = pointer_trace_name(raw.kind);
    perf::TraceScope trace(traced != nullptr ? perf::ActiveProfileTrace() : nullptr, traced, "pointer");
    trace.Arg("window", raw.window);
    trace.Arg("button", raw.button);
    trace.Arg("x", static_cast<std::int64_t>(raw.x));
    trace.Arg("y", static_cast<std::int64_t>(raw.y));
    Id window = window_for_backend(raw.window);
    std::int64_t type = 0;
    switch (raw.kind) {
    case EventKind::kMouseDown:
        g_pressed_buttons |= std::uint64_t{1} << (static_cast<unsigned>(raw.button) & 63U);
        type = raw.button == 0 ? kLeftDown : raw.button == 1 ? kRightDown : kOtherDown;
        follow_click(window);
        break;
    case EventKind::kMouseUp:
        g_pressed_buttons &= ~(std::uint64_t{1} << (static_cast<unsigned>(raw.button) & 63U));
        type = raw.button == 0 ? kLeftUp : raw.button == 1 ? kRightUp : kOtherUp;
        break;
    case EventKind::kMouseMoved: type = kMoved; break;
    case EventKind::kMouseDragged:
        type = raw.button == 0 ? kLeftDrag : raw.button == 1 ? kRightDrag : kOtherDrag;
        break;
    case EventKind::kScroll: type = kScroll; break;
    case EventKind::kKeyDown: type = kKeyDown; break;
    case EventKind::kKeyUp: type = kKeyUp; break;
    case EventKind::kFlagsChanged: type = kFlags; break;
    case EventKind::kMouseEntered:
    case EventKind::kMouseExited: {
        const bool entered = raw.kind == EventKind::kMouseEntered;
        g_pointer_inside = entered;
        if (!entered && !mouse_associated()) return;
        if (entered) place_pointer_in(window);
        if (g_client_inside != entered) deliver_crossing(window, entered);
        return;
    }
    case EventKind::kTextEditing:
    case EventKind::kTextInput: text_input_deliver(window != nullptr ? key_holder(window) : key_window(), raw); return;
    case EventKind::kPaste: send_paste(window != nullptr ? key_holder(window) : key_window()); return;
    case EventKind::kDrop:
        if (window != nullptr) drop_from_outside(window, raw);
        return;
    case EventKind::kKeyboardLayout: note_keyboard_layout(); return;
    case EventKind::kQuit: msg<void>(app, "terminate:", nullptr); return;
    case EventKind::kNone:
    case EventKind::kWake: return;
    default:
        if (window != nullptr) window_deliver(window, raw);
        return;
    }
    if (window == nullptr) window = key_window();
    if (window == nullptr) return;
    if (type == kKeyDown || type == kKeyUp || type == kFlags) window = key_holder(window);
    double x = raw.x, y = raw.y, dx = raw.dx, dy = raw.dy;
    if (type != kKeyDown && type != kKeyUp && type != kFlags) {
        if (raw.relative) {
            x = g_pointer.x, y = g_pointer.y;
        } else {
            g_pointer.x = x, g_pointer.y = y;
        }
        follow_name_click(type, window, x, y);
        if (follow_window_drag(type) || follow_title_drag(type) || follow_edges(window, type) ||
            follow_title_buttons_press(window, type))
            return;
    }
    const bool motion = type == kMoved || type == kLeftDrag || type == kRightDrag || type == kOtherDrag;
    if (motion && window != nullptr && g_client_inside == false) {
        const Rect& content = S(S(window).content_view != nullptr ? S(window).content_view : window).frame;
        if (raw.relative) g_pointer.x = content.size.width / 2, g_pointer.y = content.size.height / 2;
        deliver_crossing(window, true);
    }
    if (motion) {
        const std::lock_guard guard(g_warp_lock);
        dx += std::exchange(g_warp_x, 0.0), dy += std::exchange(g_warp_y, 0.0);
        g_warp_before_lock.reset();
    }
    if (type != kScroll) {
        g_pointer.carry_x += dx, g_pointer.carry_y += dy;
        dx = std::trunc(g_pointer.carry_x), dy = std::trunc(g_pointer.carry_y);
        g_pointer.carry_x -= dx, g_pointer.carry_y -= dy;
    }
    const std::optional<Point> scrolled = type == kScroll && host_displays() ? g_scroll.pixels(dx, dy) : std::nullopt;
    if (scrolled && scrolled->x == 0 && scrolled->y == 0) return;
    const double h = content_height(window);
    Id event = make_event(type, window, Point{x, h - y});
    // Qt takes no key from AltGr's own bit. A web panel does, and would take Option for Alt.
    const bool qt_modifier = type == kFlags && is_qt_input(S(window).first_responder);
    set_number_prop(event, "modifierFlags",
                    static_cast<double>(qt_modifier ? platform::WithAltGrAsOption(raw.modifiers) : raw.modifiers));
    set_number_prop(event, "buttonNumber", raw.button);
    set_number_prop(event, "clickCount", raw.click_count);
    set_number_prop(event, "keyCode", raw.key);
    set_number_prop(event, "repeat", raw.repeat);
    set_number_prop(event, "deltaX", dx);
    set_number_prop(event, "deltaY", dy);
    // Roblox scales a non-precise wheel's scrollingDelta by 500/1000 (MacScrollWheel*GainThousandths), expecting
    // macOS's accelerated wheel values; twice the tick count gives one step per tick, as on Windows.
    constexpr double kWheelTick = 2;
    set_number_prop(event, "scrollingDeltaX", scrolled ? scrolled->x : type == kScroll ? dx * kWheelTick : dx);
    set_number_prop(event, "scrollingDeltaY", scrolled ? scrolled->y : type == kScroll ? dy * kWheelTick : dy);
    set_number_prop(event, "hasPreciseScrollingDeltas", scrolled ? 1 : 0);
    set_number_prop(event, "timestamp",
                    static_cast<double>(std::chrono::duration_cast<std::chrono::microseconds>(
                                            std::chrono::steady_clock::now().time_since_epoch())
                                            .count()) /
                        1e6);
    constexpr std::uint64_t kShortcut =
        platform::kMacFlagCommand | platform::kMacFlagControl | platform::kMacFlagOption;
    if (host_displays() && (type == kKeyDown || type == kKeyUp) && raw.text.empty() && raw.unmodified_text.empty() &&
        (raw.modifiers & kShortcut) != 0) {
        // A dead key: a Mac still names its accent in a shortcut, and Qt looks none up for a key without a character.
        const auto key = static_cast<std::uint16_t>(raw.key);
        const bool shift = (raw.modifiers & platform::kMacFlagShift) != 0;
        const char16_t c = layout_character(key, shift).value_or(us_character(key, shift));
        if (c >= u' ') {
            const std::string named = platform::KeyText(c);
            set_object_prop(event, "characters", string_utf8(named));
            set_object_prop(event, "charactersIgnoringModifiers", string_utf8(named));
        }
    }
    if (!raw.text.empty() || !raw.unmodified_text.empty()) {
        std::string characters = raw.text;
        if (host_displays() && (raw.modifiers & platform::kMacFlagCommand) != 0 && !layout_is_latin()) {
            // Qt's text boxes know Ctrl+C by its letter.
            const bool shift = (raw.modifiers & platform::kMacFlagShift) != 0;
            const char16_t c = us_character(static_cast<std::uint16_t>(raw.key), shift);
            if (c >= u' ') characters = platform::KeyText(c);
        }
        set_object_prop(event, "characters", string_utf8(characters));
        set_object_prop(event, "charactersIgnoringModifiers",
                        string_utf8(raw.unmodified_text.empty() ? raw.text : raw.unmodified_text));
    }
    if (!drag_takes(drag_input(type, raw.key, Point{x, h - y}), window, event)) msg<void>(app, "sendEvent:", event);
    objc::release(event);
    const bool menu_key = type == kKeyDown && raw.key == platform::kMacMenuKey && !raw.repeat && !raw.text.empty();
    if (menu_key && key_window() != nullptr && is_qt_input(S(key_window()).first_responder)) open_qt_context_menu();
}

void click_name(appkit::EventKind kind, const MenuNameClicks::Spot& at, Id app) {
    if (!is_open(at.window)) return;
    appkit::RawEvent event;
    event.kind = kind;
    event.window = S(at.window).backend_id;
    event.x = at.x, event.y = at.y;
    convert_raw(event, app);
}

void end_name_repeat(Id app) {
    if (!g_held_repeat) return;
    click_name(appkit::EventKind::kMouseUp, g_held_repeat->at, app);
    g_held_repeat.reset();
}

void repeat_name_click(Id app) {
    const auto now = std::chrono::steady_clock::now();
    if (g_held_repeat && now >= g_held_repeat->until) end_name_repeat(app);
    const auto click = g_name_clicks.due(now);
    if (!click || g_pressed_buttons != 0 || !is_open(click->window) || menu_is_open_over(click->window)) return;
    g_held_repeat = HeldRepeat{*click, now + MenuNameClicks::kHeldFor};
    click_name(appkit::EventKind::kMouseDown, *click, app);
}

Id event_add_monitor(Class, Sel, std::uint64_t mask, const void* handler) {
    Id token = make_instance(&objc::g_nsobject_class);
    monitors()[token] = Monitor{mask, block_copy(handler)};
    return token;
}
void event_remove_monitor(Class, Sel, Id token) {
    const auto it = monitors().find(token);
    if (it == monitors().end()) return;
    block_release(it->second.block);
    monitors().erase(it);
}
float event_pressure(Id, Sel) { return 0.0f; }
Id event_mouse_with_type(Class, Sel, std::uint64_t type, Point location, std::uint64_t flags, double timestamp,
                         std::int64_t window_number, Id, std::int64_t, std::int64_t click_count, float) {
    Id event =
        make_event(static_cast<std::int64_t>(type), window_for_backend(static_cast<int>(window_number)), location);
    set_number_prop(event, "windowNumber", static_cast<double>(window_number));
    set_number_prop(event, "modifierFlags", static_cast<double>(flags));
    set_number_prop(event, "timestamp", timestamp);
    set_number_prop(event, "clickCount", static_cast<double>(click_count));
    return objc::autorelease(event);
}
// It belongs to no window, so its location is the screen's.
Id event_with_cg_event(Class, Sel, Id source) {
    if (source == nullptr) return nullptr;
    const cg::MouseEvent from = cg::mouse_event(source);
    Id event = make_event(from.type, nullptr, Point{from.location.x, screen_height() - from.location.y});
    set_number_prop(event, "modifierFlags", static_cast<double>(from.flags));
    set_number_prop(event, "buttonNumber", static_cast<double>(from.button));
    set_number_prop(event, "clickCount", static_cast<double>(from.clicks));
    return objc::autorelease(event);
}
Id event_cg_event(Id self, Sel) {
    Point at{slot(self, "locationInWindow").v[0], slot(self, "locationInWindow").v[1]};
    if (Id window = object_prop(self, "window"); window != nullptr) {
        at.x += S(window).frame.origin.x;
        at.y += S(window).frame.origin.y;
    }
    const auto number = [&](const char* key) { return static_cast<std::int64_t>(number_prop(self, key)); };
    const cg::MouseEvent event{
        .type = static_cast<std::uint32_t>(number("type")),
        .flags = static_cast<std::uint64_t>(number("modifierFlags")),
        .location = {at.x, screen_height() - at.y},
        .button = number("buttonNumber"),
        .clicks = number("clickCount")};
    return objc::autorelease(cg::new_event(event, number("keyCode")));
}
Id event_other_with_type(Class, Sel, std::uint64_t type, Point location, std::uint64_t flags, double timestamp,
                         std::int64_t window_number, Id, std::int16_t subtype, std::int64_t data1, std::int64_t data2) {
    Id event =
        make_event(static_cast<std::int64_t>(type), window_for_backend(static_cast<int>(window_number)), location);
    set_number_prop(event, "windowNumber", static_cast<double>(window_number));
    set_number_prop(event, "modifierFlags", static_cast<double>(flags));
    set_number_prop(event, "timestamp", timestamp);
    set_number_prop(event, "subtype", subtype);
    // Doubles hold user-space pointers exactly, which apps pass here.
    set_number_prop(event, "data1", static_cast<double>(data1));
    set_number_prop(event, "data2", static_cast<double>(data2));
    return objc::autorelease(event);
}
Id event_description(Id self, Sel) {
    return string_utf8("NSEvent type=" + std::to_string(static_cast<int>(number_prop(self, "type"))));
}

// ---- NSApplication.

// No Mac menu bar is shown here, so a Qt app draws its QMenuBar inside the window instead. Qt reads the
// attribute as each menu bar is made; Qt's Cocoa plugin asks for the application before making any.
void draw_qt_menu_bars_in_windows() {
    constexpr int kDontUseNativeMenuBar = 6;
    bool known = false;
    const auto set_attribute =
        find_loaded_symbol("__ZN16QCoreApplication12setAttributeEN2Qt20ApplicationAttributeEb", &known);
    if (!set_attribute) return;
    reinterpret_cast<void (*)(int, bool)>(*set_attribute)(kDontUseNativeMenuBar, true);
    std::fputs("[nightcap] AppKit: Qt menu bars draw inside their windows\n", stderr);
}

Id app_shared(Class cls, Sel) {
    if (g_app == nullptr) {
        draw_qt_menu_bars_in_windows();
        if (host_displays()) style_qt_menus();
        Class principal = cls;
        if (!objc::class_inherits(principal, objc::class_named("NSApplication")))
            principal = objc::class_named("NSApplication");
        g_app = msg(cmsg(principal, "alloc"), "init");
        *app_variable() = g_app;
    }
    return g_app;
}

Id notification(const char* name, Id object) {
    return cmsg(g_classes.notification, "notificationWithName:object:userInfo:", notification_name(name), object,
                static_cast<Id>(nullptr));
}

void activate(Id app) {
    if (g_active) return;
    tell_delegate(app, "applicationWillBecomeActive:", notification("NSApplicationWillBecomeActiveNotification", app));
    g_active = g_ever_active = true;
    post("NSApplicationDidBecomeActiveNotification", app);
    tell_delegate(app, "applicationDidBecomeActive:", notification("NSApplicationDidBecomeActiveNotification", app));
}

void resign(Id app) {
    if (!g_active) return;
    tell_delegate(app, "applicationWillResignActive:", notification("NSApplicationWillResignActiveNotification", app));
    g_active = false;
    post("NSApplicationDidResignActiveNotification", app);
    tell_delegate(app, "applicationDidResignActive:", notification("NSApplicationDidResignActiveNotification", app));
}

void follow_focus(Id app) {
    if (!g_focus_changed && !g_resign_owed) return;
    const bool changed = std::exchange(g_focus_changed, false);
    if (key_window() != nullptr) {
        g_resign_owed = false;
        if (changed && g_ever_active) activate(app);
        return;
    }
    if (changed) {
        g_resign_owed = true;
        return;
    }
    if (std::exchange(g_resign_owed, false)) resign(app);
}

void open_links(Id app) {
    Id delegate = S(app).delegate;
    const bool deliverable = delegate != nullptr && responds(delegate, "application:openURLs:");
    const OpenUrlSource source = g_url_source.load();
    if (!deliverable && source != nullptr && takes_url_events()) {
        for (const std::string& link : source()) {
            std::fputs("[nightcap] opening a link from the desktop\n", stderr);
            if (Id front = main_window()) appkit_backend().raise(S(front).backend_id);
            send_url_event(link);
        }
        return;
    }
    std::vector<std::pair<std::string, std::string>> links;
    if (deliverable && source != nullptr) {
        for (std::string& link : source()) links.emplace_back(std::move(link), "link");
    }
    if (deliverable) {
        const std::lock_guard guard(g_own_links_lock);
        for (auto& link : std::exchange(g_own_links, {})) links.push_back(std::move(link));
    }
    if (links.empty() || !deliverable) return;
    const OpenedLinkObserver observer = g_link_observer.load();
    std::vector<Id> urls;
    for (const auto& [link, origin] : links) {
        Id url = cmsg(objc::class_named("NSURL"), "URLWithString:", string_utf8(link));
        if (url == nullptr) continue;
        urls.push_back(url);
        if (observer != nullptr) observer(origin);
    }
    if (!urls.empty()) msg<void>(delegate, "application:openURLs:", app, array_from(urls));
}

bool raise_front_window(const std::string& activation_token) {
    if (g_terminating) return false;
    const auto shown = [](Id window) { return S(window).visible || S(window).miniaturized; };
    Id front = main_window();
    if (front == nullptr || !shown(front)) {
        const std::vector<Id>& windows = open_windows();
        const auto found = std::ranges::find_if(windows, shown);
        if (found == windows.end()) return false;
        front = *found;
    }
    if (S(front).miniaturized) appkit_backend().restore(S(front).backend_id);
    appkit_backend().activate(S(front).backend_id, activation_token);
    return true;
}

void open_files(Id app) {
    const OpenUrlSource source = g_file_source.load();
    Id delegate = S(app).delegate;
    if (source == nullptr || delegate == nullptr || !responds(delegate, "application:openFiles:")) return;
    std::vector<Id> paths;
    for (const std::string& path : source()) paths.push_back(string_utf8(path));
    if (paths.empty()) return;
    std::fprintf(stderr, "[nightcap] opening %zu file(s) from the desktop\n", paths.size());
    if (Id front = main_window()) appkit_backend().raise(S(front).backend_id);
    msg<void>(delegate, "application:openFiles:", app, array_from(paths));
}

void app_finish_launching(Id app, Sel) {
    if (g_launched) return;
    g_launched = true;
    tell_delegate(app,
                  "applicationWillFinishLaunching:", notification("NSApplicationWillFinishLaunchingNotification", app));
    open_links(app);
    open_files(app);
    tell_delegate(app,
                  "applicationDidFinishLaunching:", notification("NSApplicationDidFinishLaunchingNotification", app));
    post("NSApplicationDidFinishLaunchingNotification", app);
    activate(app);
}

void app_activate(Id app, Sel, signed char) { activate(app); }
signed char app_is_active(Id, Sel) { return g_active ? 1 : 0; }
signed char app_is_hidden(Id, Sel) { return 0; }
signed char app_is_running(Id, Sel) { return g_launched && !g_stop ? 1 : 0; }
Id app_delegate(Id self, Sel) { return S(self).delegate; }
void app_set_delegate(Id self, Sel, Id delegate) { S(self).delegate = delegate; }
Id app_key_window(Id, Sel) { return key_window(); }
Id app_main_window(Id, Sel) { return main_window(); }
Id app_current_event(Id, Sel) { return g_current_event; }

void app_stop(Id, Sel, Id) {
    g_stop = true;
    appkit_backend().wake();
}

void app_terminate(Id app, Sel, Id) {
    if (g_terminating) return;
    Id delegate = S(app).delegate;
    if (delegate != nullptr && responds(delegate, "applicationShouldTerminate:")) {
        const std::int64_t answer = msg<std::int64_t>(delegate, "applicationShouldTerminate:", app);
        if (answer == kTerminateLater) {
            g_quit_asked.store(true, std::memory_order_relaxed);
            if (!g_terminate_reply_due) g_terminate_reply_due = std::chrono::steady_clock::now() + kTerminateReplyWait;
        }
        // A cancelled quit keeps the session playing.
        if (answer != kTerminateNow) return;
    }
    g_quit_asked.store(true, std::memory_order_relaxed);
    g_terminating = true;
    tell_delegate(app, "applicationWillTerminate:", notification("NSApplicationWillTerminateNotification", app));
    g_stop = true;
    appkit_backend().wake();
}

void app_reply_terminate(Id, Sel, signed char should) {
    g_terminate_reply_due.reset();
    if (should == 0) return;
    g_quit_asked.store(true, std::memory_order_relaxed);
    g_terminating = true;
    g_stop = true;
    appkit_backend().wake();
}

void quit_if_last_window_closed(Id app) {
    if (!std::exchange(g_window_closed, false) || !g_launched || g_terminating || any_window_visible()) return;
    Id delegate = S(app).delegate;
    if (delegate == nullptr || !responds(delegate, "applicationShouldTerminateAfterLastWindowClosed:")) return;
    if (msg<signed char>(delegate, "applicationShouldTerminateAfterLastWindowClosed:", app) == 0) return;
    std::fputs("[nightcap] AppKit: the last window closed, so the app quits\n", stderr);
    msg<void>(app, "terminate:", nullptr);
}

void quit_if_reply_overdue(Id app) {
    if (!g_terminate_reply_due || std::chrono::steady_clock::now() < *g_terminate_reply_due) return;
    std::fprintf(stderr,
                 "[nightcap] AppKit: the app asked to quit later and gave no answer in %llds, so it quits now\n",
                 static_cast<long long>(kTerminateReplyWait.count()));
    app_reply_terminate(app, nullptr, 1);
}

// One pass of the main loop, asleep for up to `limit` seconds until there is something to do.
void wait_and_pump(double limit) {
    // Work posted to the main thread wakes the run loop's eventfd directly. SDL's
    // own wake goes through a compositor round trip on Wayland: 72 us mean, 320 us
    // p99, against 9 us and 70 us for the eventfd. So the first part of a wait is
    // on the eventfd alone; input that arrives then waits at most this long.
    constexpr double kDirectWaitSeconds = 0.002;
    const double wait = std::min(runloop_next_wait(runloop_main()), limit);
    if (wait >= 0.001) {
        const double direct = std::min(wait, kDirectWaitSeconds);
        const double rest = wait - direct;
        const bool woken = runloop_wait(runloop_main(), direct);
        app_pump(!woken && rest >= 0.001 ? static_cast<int>(rest * 1000.0) : 0);
        return;
    }
    runloop_wait(runloop_main(), wait);
    app_pump(0);
}
constexpr double kLongestWaitSeconds = 0.1;

// Qt posts events to end its waits, and puts back what a wait returned for the next pass to send.
void send_posted_events(Id app) {
    if (!host_displays()) return;
    for (Id event : std::exchange(g_posted, {})) {
        msg<void>(app, "sendEvent:", event);
        objc::release(event);
    }
}

void app_run(Id app, Sel) {
    app_finish_launching(app, nullptr);
    g_stop = false;
    while (!g_stop) {
        wait_and_pump(kLongestWaitSeconds);
        send_posted_events(app);
    }
    g_stop = false;
}

// Input goes straight to sendEvent: from the pump, so a wait ends with nothing to return once anything happened.
// Qt's loops ask again; without the wait they'd spin for as long as a dialog is open.
Id app_next_event(Id, Sel, std::uint64_t, Id until, Id, signed char) {
    if (!g_posted.empty()) {
        Id event = g_posted.front();
        g_posted.erase(g_posted.begin());
        return keep(event);
    }
    const double left = host_displays() && until != nullptr ? msg<double>(until, "timeIntervalSinceNow") : 0;
    if (left > 0)
        wait_and_pump(std::min(left, kLongestWaitSeconds));
    else
        app_pump(0);
    return nullptr;
}
void app_post_event(Id, Sel, Id event, signed char at_start) {
    objc::retain(event);
    g_posted.insert(at_start != 0 ? g_posted.begin() : g_posted.end(), event);
}
void ignore_object_app(Id, Sel, Id) {}
Id app_windows(Id, Sel) { return array_from(open_windows()); }
signed char app_send_action(Id, Sel, void* action, Id target, Id from) {
    if (target == nullptr || action == nullptr || !responds(target, reinterpret_cast<const char*>(action))) return 0;
    msg<void>(target, reinterpret_cast<const char*>(action), from);
    return 1;
}
Id app_effective_appearance(Id, Sel) { return cmsg(objc::class_named("NSAppearance"), "currentAppearance"); }
void app_update_windows(Id, Sel) {}

float event_rotation(Id self, Sel) { return static_cast<float>(number_prop(self, "rotation")); }
float event_tangential_pressure(Id self, Sel) { return static_cast<float>(number_prop(self, "tangentialPressure")); }
std::uint64_t event_pressed_buttons(Class, Sel) { return g_pressed_buttons; }
std::atomic<std::optional<int> (*)()> g_read_double_click{nullptr};
std::atomic<int> g_double_click_ms{0};
// Studio's panels ask, from any thread; Qt keeps its own 400 ms.
double event_double_click_interval(Class, Sel) {
    constexpr int kMacDefaultMs = 500;
    if (!host_displays()) return kMacDefaultMs / 1000.0;
    int ms = g_double_click_ms.load(std::memory_order_relaxed);
    if (ms == 0) {
        const auto read = g_read_double_click.load();
        ms = read != nullptr ? read().value_or(kMacDefaultMs) : kMacDefaultMs;
        g_double_click_ms.store(ms, std::memory_order_relaxed);
    }
    return ms / 1000.0;
}
// Global monitors watch other processes' events, which never reach this one; the token only has to be removable.
Id event_add_global_monitor(Class, Sel, std::uint64_t, const void*) { return make_instance(&objc::g_nsobject_class); }
Id event_touches(Id, Sel, std::uint64_t, Id) { return cmsg(objc::class_named("NSSet"), "set"); }
Id event_enter_exit_with_type(Class, Sel, std::uint64_t type, Point location, std::uint64_t flags, double timestamp,
                              std::int64_t window_number, Id, std::int64_t, std::int64_t tracking_number, void*) {
    Id event =
        make_event(static_cast<std::int64_t>(type), window_for_backend(static_cast<int>(window_number)), location);
    set_number_prop(event, "windowNumber", static_cast<double>(window_number));
    set_number_prop(event, "modifierFlags", static_cast<double>(flags));
    set_number_prop(event, "timestamp", timestamp);
    set_number_prop(event, "trackingNumber", static_cast<double>(tracking_number));
    return objc::autorelease(event);
}

constexpr std::int64_t kModalStop = -1000, kModalContinue = -1002;
struct ModalSession {
    Id window;
    std::optional<std::int64_t> result;
};
std::vector<ModalSession*> g_modal_sessions;

void* app_begin_modal(Id self, Sel, Id window) {
    auto* session = new ModalSession{window, std::nullopt};
    g_modal_sessions.push_back(session);
    set_object_prop(self, "modalWindow", window);
    open_dialog_over(window);
    msg<void>(window, "makeKeyAndOrderFront:", nullptr);
    return session;
}
std::int64_t app_run_modal_session(Id app, Sel, void* session) {
    send_posted_events(app);
    app_pump(0);
    // An event handler may have ended the session during the pump.
    if (std::ranges::find(g_modal_sessions, session) == g_modal_sessions.end()) return kModalStop;
    return static_cast<ModalSession*>(session)->result.value_or(kModalContinue);
}
void app_end_modal(Id self, Sel, void* raw) {
    auto* session = static_cast<ModalSession*>(raw);
    std::erase(g_modal_sessions, session);
    set_object_prop(self, "modalWindow", g_modal_sessions.empty() ? nullptr : g_modal_sessions.back()->window);
    delete session;
}
std::int64_t app_run_modal(Id self, Sel, Id window) {
    constexpr int kModalPollMs = 10;
    constexpr std::int64_t kModalAbort = -1001;
    if (window == nullptr) return kModalAbort;
    // The color and font panels aren't windows here. Nothing can stop the session of one that isn't on screen.
    const bool panel = !msg<bool>(window, "isKindOfClass:", as_id(objc::class_named("NSWindow")));
    const auto gone = [&] { return panel && !msg<bool>(window, "isVisible"); };
    if (panel) msg<void>(window, "makeKeyAndOrderFront:", nullptr);
    if (gone()) return kModalAbort;
    auto* session = static_cast<ModalSession*>(app_begin_modal(self, nullptr, window));
    while (!session->result && !g_terminating && !gone()) app_pump(kModalPollMs);
    const std::int64_t result = session->result.value_or(kModalStop);
    app_end_modal(self, nullptr, session);
    return result;
}
void app_stop_modal_with_code(Id, Sel, std::int64_t code) {
    if (!g_modal_sessions.empty()) g_modal_sessions.back()->result = code;
}
void app_stop_modal(Id self, Sel) { app_stop_modal_with_code(self, nullptr, kModalStop); }

Id app_window_with_number(Id, Sel, std::int64_t number) {
    for (Id window : open_windows()) {
        if (S(window).number == number) return window;
    }
    return nullptr;
}
void app_enumerate_windows(Id, Sel, std::uint64_t, const void* block) {
    const std::vector<Id> windows = open_windows();
    for (Id window : windows) {
        signed char stop = 0;
        call_block<void>(block, window, &stop);
        if (stop != 0) break;
    }
}
std::int64_t app_request_attention(Id, Sel, std::uint64_t) { return 0; }
void app_cancel_attention(Id, Sel, std::int64_t) {}
Id app_focused_element(Id, Sel) { return nullptr; }

}  // namespace

std::uint64_t pressed_buttons() { return g_pressed_buttons; }

bool blocked_by_modal(Id window) {
    if (object_prop(window, "attachedSheet") != nullptr) return true;
    if (g_modal_sessions.empty() || g_modal_sessions.back()->window == window) return false;
    return std::ranges::contains(g_modal_sessions, window, &ModalSession::window) ||
           msg<signed char>(window, "worksWhenModal") == 0;
}

void set_current_event(Id event) {
    if (event == g_current_event) return;
    objc::retain(event);
    if (g_current_event != nullptr) objc::release(g_current_event);
    g_current_event = event;
}

void app_run_until(const bool& done) {
    while (!done && !g_terminating) wait_and_pump(kLongestWaitSeconds);
}

void note_menu_opened(Id over) { g_name_clicks.menu_opened(over); }

std::uint32_t current_modifier_flags() { return g_modifier_flags.load(std::memory_order_relaxed); }

Id* app_variable() {
    static Id variable = nullptr;
    return &variable;
}

void app_pump(int timeout_ms) {
    constexpr std::uint64_t kTracedNs = 200'000;
    perf::TraceWriter* const trace = perf::ActiveProfileTrace();
    const auto now = [trace] { return trace != nullptr ? perf::TraceClockNanos() : 0; };
    std::vector<appkit::RawEvent> raw;
    if (!g_waiting.empty()) timeout_ms = 0;
    constexpr int kRepeatPollMs = 10;
    if (g_held_repeat || g_name_clicks.waiting()) timeout_ms = std::min(timeout_ms, kRepeatPollMs);
    const std::uint64_t polled = now();
    const std::uint64_t wait_start = timeout_ms > 0 ? graphics::pacing::Now() : 0;
    text_input_follow_text_box();
    // As at the end of a Mac run loop pass, before it waits.
    display_dirty_windows();
    constexpr int kCutPollMs = 20;
    if (mtl::cut_windows()) timeout_ms = std::min(timeout_ms, kCutPollMs);
    appkit_backend().poll(timeout_ms, raw);
    if (timeout_ms > 0 && raw.empty()) {
        graphics::pacing::Sample(
            graphics::pacing::Stat::kPumpOvershoot,
            static_cast<std::int64_t>(graphics::pacing::Now() - wait_start) - std::int64_t{timeout_ms} * 1'000'000);
    }
    const std::uint64_t delivered = now();
    if (trace != nullptr && (timeout_ms > 0 || !raw.empty() || delivered - polled >= kTracedNs)) {
        trace->Slice("wait for events", "input", polled, delivered,
                     {{"timeout_ms", timeout_ms}, {"events", static_cast<std::int64_t>(raw.size())}});
    }
    Id app = app_shared(nullptr, nullptr);
    const bool queued = host_displays();
    if (queued) std::ranges::move(raw, std::back_inserter(g_waiting));
    if (!raw.empty() || !g_waiting.empty()) {
        const graphics::pacing::MainScope scope("deliver input events");
        while (!g_waiting.empty()) {
            const appkit::RawEvent event = std::move(g_waiting.front());
            g_waiting.pop_front();
            if (event.kind == appkit::EventKind::kMouseDown) end_name_repeat(app);
            convert_raw(event, app);
            if (!g_waiting.empty() && typing(event.kind)) drain_main_queue(std::chrono::milliseconds(0));
        }
        for (std::size_t i = 0; !queued && i < raw.size(); ++i) {
            convert_raw(raw[i], app);
            // macOS runs the main queue between events. Roblox's chat commits typed text and empties its text view from
            // the main queue, dropping text that arrives before that runs.
            if (i + 1 < raw.size() && typing(raw[i].kind)) drain_main_queue(std::chrono::milliseconds(0));
        }
    }
    follow_focus(app);
    follow_lock_crossing();
    follow_refit();
    if (g_held_repeat || g_name_clicks.waiting()) repeat_name_click(app);
    const std::uint64_t ran = now();
    if (trace != nullptr && !raw.empty()) trace->Slice("deliver events", "input", delivered, ran);
    runloop_run(runloop_main(), 0, false);
    if (trace != nullptr) {
        const std::uint64_t done = now();
        if (done - ran >= kTracedNs) trace->Slice("main run loop", "runloop", ran, done);
    }
    if (g_launched) {
        open_links(app);
        open_files(app);
    }
    quit_if_last_window_closed(app);
    quit_if_reply_overdue(app);
}

void app_wait_modal(const std::atomic<bool>& done, bool keep_running) {
    constexpr int kModalPollMs = 50;
    const auto dropped = [](appkit::EventKind kind) {
        using enum appkit::EventKind;
        switch (kind) {
        case kMouseDown:
        case kMouseMoved:
        case kMouseDragged:
        case kScroll:
        case kKeyDown:
        case kMouseEntered:
        case kMouseExited:
        case kTextEditing:
        case kTextInput:
        case kPaste: return true;
        default: return false;
        }
    };
    const auto closes = [](appkit::EventKind kind) {
        return kind == appkit::EventKind::kWindowClose || kind == appkit::EventKind::kQuit;
    };
    Id app = app_shared(nullptr, nullptr);
    std::vector<appkit::RawEvent> held;
    std::vector<appkit::RawEvent> raw;
    while (!done.load(std::memory_order_acquire)) {
        raw.clear();
        if (keep_running) display_dirty_windows();
        appkit_backend().poll(kModalPollMs, raw);
        for (appkit::RawEvent& event : raw) {
            if (dropped(event.kind)) continue;
            if (keep_running && !closes(event.kind))
                convert_raw(event, app);
            else
                held.push_back(std::move(event));
        }
        if (keep_running) runloop_run(runloop_main(), 0, false);
    }
    for (const appkit::RawEvent& event : held) convert_raw(event, app);
}

void note_window_closed() {
    g_window_closed = true;
    appkit_backend().wake();
}

void set_url_source(OpenUrlSource source) { g_url_source.store(source); }
void set_file_source(OpenUrlSource source) { g_file_source.store(source); }

void open_in_app(std::string link, std::string_view origin) {
    {
        const std::lock_guard guard(g_own_links_lock);
        g_own_links.emplace_back(std::move(link), std::string(origin));
    }
    appkit_backend().wake();
}

}

namespace nightcap::darwin {

void set_open_url_source(OpenUrlSource source) { ak::set_url_source(source); }
void set_open_file_source(OpenUrlSource source) { ak::set_file_source(source); }

void set_opened_link_observer(OpenedLinkObserver observer) { ak::g_link_observer.store(observer); }

void open_link_in_app(std::string link, std::string_view origin) { ak::open_in_app(std::move(link), origin); }

void reset_app_launch_for_testing() {
    ak::g_launched = false;
    ak::g_stop = false;
    ak::g_terminating = false;
    ak::g_window_closed = false;
    ak::g_quit_asked.store(false, std::memory_order_relaxed);
    ak::g_terminate_reply_due.reset();
}

std::vector<std::string> take_app_links_for_testing() {
    const std::lock_guard guard(ak::g_own_links_lock);
    std::vector<std::string> links;
    for (auto& link : std::exchange(ak::g_own_links, {})) links.push_back(std::move(link.first));
    return links;
}

bool app_quit_asked() { return ak::g_quit_asked.load(std::memory_order_relaxed); }

void appkit::refit_windows() { ak::g_refit_asked.store(true, std::memory_order_relaxed); }

void request_app_quit() {
    ak::g_quit_asked.store(true, std::memory_order_relaxed);
    queue_async_f(main_queue_object(), nullptr,
                  [](void*) { ak::msg<void>(ak::app_shared(nullptr, nullptr), "terminate:", nullptr); });
}

bool bring_app_to_front(std::chrono::milliseconds wait, std::string activation_token) {
    struct Request {
        std::string token;
        std::promise<bool> raised;
        // Set once nobody waits: a window raised long after the click would take the focus from something else.
        std::atomic<bool> dropped{false};
    };
    using Shared = std::shared_ptr<Request>;
    const Shared request = std::make_shared<Request>();
    request->token = std::move(activation_token);
    std::future<bool> raised = request->raised.get_future();
    queue_async_f(main_queue_object(), new Shared(request), [](void* context) {
        const std::unique_ptr<Shared> asked(static_cast<Shared*>(context));
        Request& run = **asked;
        run.raised.set_value(!run.dropped.load() && ak::raise_front_window(run.token));
    });
    if (raised.wait_for(wait) == std::future_status::ready) return raised.get();
    request->dropped.store(true);
    return false;
}

}

namespace nightcap::darwin::ak {

void note_focus_changed() { g_focus_changed = true; }

void start_window_drag(Id window, Sel, Id) {
    if (S(window).own_title_bar) {
        if ((g_pressed_buttons & 1) == 0 || S(window).fullscreen || blocked_by_modal(window)) return;
        g_title_drag = TitleDrag{window, S(window).frame, desktop_pointer()};
        // The release goes to the drag, not to the view that was pressed.
        return forget_held_views();
    }
    if (S(window).popup_of == nullptr || (g_pressed_buttons & 1) == 0) return;
    const Point at = mouse_location_class(nullptr, nullptr);
    const Point origin = S(window).frame.origin;
    g_window_drag = WindowDrag{window, Point{at.x - origin.x, at.y - origin.y}};
}

void forget_drag_target(Id view) {
    if (g_cursor_view == view) g_cursor_view = nullptr;
    for (Id& held : g_drag_targets) {
        if (held == view) held = nullptr;
    }
}

void forget_held_views() { std::ranges::fill(g_drag_targets, nullptr); }

void note_centre_warp(double global_x, double global_y) {
    const Point cursor = pointer_from_top_left();
    const std::lock_guard guard(g_warp_lock);
    g_warp_x += global_x - cursor.x, g_warp_y += global_y - cursor.y;
}

void clear_centre_warp() {
    const std::lock_guard guard(g_warp_lock);
    g_warp_x = g_warp_y = 0.0;
    g_warp_before_lock.reset();
}

Point pointer_from_top_left() {
    Point at{};
    appkit_backend().mouse_position(at.x, at.y);
    return at;
}

void note_warp_before_lock(double global_x, double global_y) {
    const Point cursor = pointer_from_top_left();
    const std::lock_guard guard(g_warp_lock);
    g_warp_before_lock = Point{global_x - cursor.x, global_y - cursor.y};
}

void take_warp_before_lock() {
    const std::lock_guard guard(g_warp_lock);
    if (!g_warp_before_lock) return;
    g_warp_x += g_warp_before_lock->x, g_warp_y += g_warp_before_lock->y;
    g_warp_before_lock.reset();
}

int application_main(int, char**) {
    Id bundle = cmsg(g_classes.bundle, "mainBundle");
    Id name = msg(bundle, "objectForInfoDictionaryKey:", constant_string("NSPrincipalClass"));
    Class principal = name != nullptr ? objc::class_named(utf8_of(name).c_str()) : nullptr;
    if (principal == nullptr) principal = objc::class_named("NSApplication");
    Id app = cmsg(principal, "sharedApplication");
    load_main_nib(app);
    set_wake_hook([] { appkit_backend().wake(); });
    msg<void>(app, "run");
    return 0;
}

void define_app() {
    Class root = &objc::g_nsobject_class;
    Class responder = objc::class_named("NSResponder");

    Builder event("NSEvent", root);
    event.ivar("_impl")
        .method("dealloc", ak_dealloc)
        .method("description", event_description)
        .method(
            "copyWithZone:", +[](Id self, Sel, void*) { return objc::retain(self); })
        .method("pressure", event_pressure)
        .method("CGEvent", event_cg_event)
        .cmethod("mouseLocation", mouse_location_class)
        .cmethod(
            "mouseEventWithType:location:modifierFlags:timestamp:windowNumber:context:eventNumber:clickCount:pressure:",
            event_mouse_with_type)
        .cmethod("eventWithCGEvent:", event_with_cg_event)
        .cmethod("otherEventWithType:location:modifierFlags:timestamp:windowNumber:context:subtype:data1:data2:",
                 event_other_with_type)
        .cmethod("addLocalMonitorForEventsMatchingMask:handler:", event_add_monitor)
        .cmethod("removeMonitor:", event_remove_monitor)
        .cmethod("addGlobalMonitorForEventsMatchingMask:handler:", event_add_global_monitor)
        .cmethod("pressedMouseButtons", event_pressed_buttons)
        .cmethod("doubleClickInterval", event_double_click_interval)
        .cmethod(
            "enterExitEventWithType:location:modifierFlags:timestamp:windowNumber:context:eventNumber:"
            "trackingNumber:userData:",
            event_enter_exit_with_type)
        .method("rotation", event_rotation)
        .method("tangentialPressure", event_tangential_pressure)
        .method("touchesMatchingPhase:inView:", event_touches);
    define_props(event, {{"type", 'i'},
                         {"window", '@'},
                         {"locationInWindow", 'p'},
                         {"windowNumber", 'i'},
                         {"modifierFlags", 'i'},
                         {"keyCode", 'i'},
                         {"characters", '@'},
                         {"charactersIgnoringModifiers", '@'},
                         {"repeat", 'b', "isARepeat"},
                         {"clickCount", 'i'},
                         {"buttonNumber", 'i'},
                         {"deltaX", 'd'},
                         {"deltaY", 'd'},
                         {"scrollingDeltaX", 'd'},
                         {"scrollingDeltaY", 'd'},
                         {"hasPreciseScrollingDeltas", 'b'},
                         {"timestamp", 'd'},
                         {"phase", 'i'},
                         {"momentumPhase", 'i'},
                         {"magnification", 'd'},
                         {"subtype", 'i'},
                         {"data1", 'i'},
                         {"data2", 'i'},
                         {"trackingArea", '@'},
                         {"trackingNumber", 'i'},
                         {"absoluteZ", 'i'},
                         {"buttonMask", 'i'},
                         {"capabilityMask", 'i'},
                         {"deviceID", 'i'},
                         {"enteringProximity", 'b', "isEnteringProximity"},
                         {"pointingDeviceType", 'i'},
                         {"vendorPointingDeviceType", 'i'},
                         {"tilt", 'p'},
                         {"directionInvertedFromDevice", 'b', "isDirectionInvertedFromDevice"}});
    event.finish();

    Builder app("NSApplication", responder);
    app.cmethod("sharedApplication", app_shared)
        .method("run", app_run)
        .method("finishLaunching", app_finish_launching)
        .method("stop:", app_stop)
        .method("terminate:", app_terminate)
        .method("replyToApplicationShouldTerminate:", app_reply_terminate)
        .method("activateIgnoringOtherApps:", app_activate)
        .method("isActive", app_is_active)
        .method("isHidden", app_is_hidden)
        .method("isRunning", app_is_running)
        .method("delegate", app_delegate)
        .method("setDelegate:", app_set_delegate)
        .method("keyWindow", app_key_window)
        .method("mainWindow", app_main_window)
        .method("currentEvent", app_current_event)
        .method("sendEvent:", app_send_event)
        .method("nextEventMatchingMask:untilDate:inMode:dequeue:", app_next_event)
        .method("postEvent:atStart:", app_post_event)
        .method("windows", app_windows)
        .method("sendAction:to:from:", app_send_action)
        .method("effectiveAppearance", app_effective_appearance)
        .method("updateWindows", app_update_windows)
        .method("hide:", ignore_object_app)
        .method("unhide:", ignore_object_app)
        .method("hideOtherApplications:", ignore_object_app)
        .method("arrangeInFront:", ignore_object_app)
        .method("orderFrontStandardAboutPanel:", ignore_object_app)
        .method("beginModalSessionForWindow:", app_begin_modal)
        .method("runModalSession:", app_run_modal_session)
        .method("endModalSession:", app_end_modal)
        .method("runModalForWindow:", app_run_modal)
        .method("stopModal", app_stop_modal)
        .method("stopModalWithCode:", app_stop_modal_with_code)
        .method("windowWithWindowNumber:", app_window_with_number)
        .method("enumerateWindowsWithOptions:usingBlock:", app_enumerate_windows)
        .method("requestUserAttention:", app_request_attention)
        .method("cancelUserAttentionRequest:", app_cancel_attention)
        .method("accessibilityApplicationFocusedUIElement", app_focused_element);
    define_props(app, {{"activationPolicy", 'i'},
                       {"mainMenu", '@'},
                       {"windowsMenu", '@'},
                       {"servicesMenu", '@'},
                       {"helpMenu", '@'},
                       {"applicationIconImage", '@'},
                       {"presentationOptions", 'i'},
                       {"modalWindow", '@'},
                       {"fullKeyboardAccessEnabled", 'b', "isFullKeyboardAccessEnabled"}});
    app.finish();

    objc::class_add_method(objc::class_named("NSWindow"), objc::sel_register("sendEvent:"),
                           reinterpret_cast<Imp>(window_send_event), "v24@0:8@16");
    objc::class_add_method(objc::class_named("NSWindow"), objc::sel_register("mouseLocationOutsideOfEventStream"),
                           reinterpret_cast<Imp>(window_mouse_location), "{CGPoint=dd}16@0:8");
}

}  // namespace nightcap::darwin::ak

namespace nightcap::darwin::appkit {
void read_double_click_time_with(std::optional<int> (*read)()) {
    ak::g_read_double_click.store(read);
    ak::g_double_click_ms.store(0, std::memory_order_relaxed);
}
}  // namespace nightcap::darwin::appkit
