// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// AppKit's responder chain, views, windows and screens.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <string_view>
#include <unordered_set>

#include "graphics/metal.h"
#include "ak.h"
#include "ak_title_row.h"
#include "ak_qt.h"
#include "keyboard.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/graphics/present_mode_policy.h"
#include "nightcap/perf/trace.h"

namespace nightcap::darwin::ak {

namespace {

constexpr double kTitleBar = 28;
constexpr std::uint64_t kStyleTitled = 1;
constexpr std::uint64_t kStyleUtility = 1ULL << 4;
constexpr std::uint64_t kStyleFullSizeContentView = 1ULL << 15;

// In Studio a full-size content view fills the frame, title bar strip included. The Player keeps the strip, which
// its clicks are mapped against.
double title_bar_height(std::uint64_t mask) {
    if ((mask & kStyleTitled) == 0) return 0;
    return (mask & kStyleFullSizeContentView) != 0 && host_displays() ? 0 : kTitleBar;
}

std::map<Sel, const char*>& keys() {
    static std::map<Sel, const char*> table;
    return table;
}

std::map<int, Id>& windows_by_backend() {
    static std::map<int, Id> table;
    return table;
}
std::vector<Id>& all_windows() {
    static std::vector<Id> list;
    return list;
}
Id g_key_window = nullptr;
Id g_main_window = nullptr;
std::vector<Id> g_open_popups;

const char* key_of(Sel cmd) { return keys().at(cmd); }
Slot& slot_of(Id self, Sel cmd) { return slot_in(S(self), key_of(cmd)); }

signed char get_b(Id self, Sel cmd) { return slot_of(self, cmd).v[0] != 0 ? 1 : 0; }
void set_b(Id self, Sel cmd, signed char value) { slot_of(self, cmd).v[0] = value != 0 ? 1 : 0; }
std::int64_t get_i(Id self, Sel cmd) { return static_cast<std::int64_t>(slot_of(self, cmd).v[0]); }
void set_i(Id self, Sel cmd, std::int64_t value) { slot_of(self, cmd).v[0] = static_cast<double>(value); }
double get_d(Id self, Sel cmd) { return slot_of(self, cmd).v[0]; }
void set_d(Id self, Sel cmd, double value) { slot_of(self, cmd).v[0] = value; }
Id get_o(Id self, Sel cmd) { return slot_of(self, cmd).obj; }
void set_o(Id self, Sel cmd, Id value) {
    if (value != nullptr) objc::retain(value);
    Slot& s = slot_of(self, cmd);
    const Id old = s.obj;
    s.obj = value;
    if (old != nullptr) objc::release(old);
}
Id get_w(Id self, Sel cmd) { return link_prop(self, key_of(cmd)); }
void set_w(Id self, Sel cmd, Id value) { set_link_prop(self, key_of(cmd), value); }
Rect get_r(Id self, Sel cmd) {
    const Slot& s = slot_of(self, cmd);
    return rect_of(s.v[0], s.v[1], s.v[2], s.v[3]);
}
void set_r(Id self, Sel cmd, Rect r) {
    Slot& s = slot_of(self, cmd);
    s.v[0] = r.origin.x, s.v[1] = r.origin.y, s.v[2] = r.size.width, s.v[3] = r.size.height;
}
Size get_s(Id self, Sel cmd) {
    const Slot& s = slot_of(self, cmd);
    return Size{s.v[0], s.v[1]};
}
void set_s(Id self, Sel cmd, Size v) {
    Slot& s = slot_of(self, cmd);
    s.v[0] = v.width, s.v[1] = v.height;
}
Point get_p(Id self, Sel cmd) {
    const Slot& s = slot_of(self, cmd);
    return Point{s.v[0], s.v[1]};
}
void set_p(Id self, Sel cmd, Point v) {
    Slot& s = slot_of(self, cmd);
    s.v[0] = v.x, s.v[1] = v.y;
}
Insets get_e(Id self, Sel cmd) {
    const Slot& s = slot_of(self, cmd);
    return Insets{s.v[0], s.v[1], s.v[2], s.v[3]};
}
void set_e(Id self, Sel cmd, Insets v) {
    Slot& s = slot_of(self, cmd);
    s.v[0] = v.top, s.v[1] = v.left, s.v[2] = v.bottom, s.v[3] = v.right;
}

std::string setter_name(const char* name) {
    std::string out = "set";
    out += name;
    out[3] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[3])));
    return out + ":";
}

Id initialized(Id self, Sel) { return self; }

Id fallback_signature(Id self, Sel, Sel selector) {
    static const Imp base = objc::find_imp(&objc::g_nsobject_class, objc::sel_register("methodSignatureForSelector:"));
    Id signature =
        reinterpret_cast<Id (*)(Id, Sel, Sel)>(base)(self, objc::sel_register("methodSignatureForSelector:"), selector);
    if (signature != nullptr) return signature;
    // One argument per colon: callers that probe a private method with this then set its arguments by index.
    std::string types = "Q@:";
    for (const char* c = selector; *c != '\0'; ++c)
        if (*c == ':') types += 'Q';
    return cmsg(g_classes.signature, "signatureWithObjCTypes:", types.c_str());
}

void fallback_forward(Id self, Sel, Id invocation) {
    static std::set<std::string> seen;
    const bool meta = objc::class_is_meta(objc::class_of(self));
    const Class cls = meta ? as_class(self) : objc::class_of(self);
    const std::string line =
        std::string(meta ? "+[" : "-[") + objc::class_name_of(cls) + " " + msg<Sel>(invocation, "selector") + "]";
    if (seen.insert(line).second)
        std::fprintf(stderr, "[nightcap] AppKit: %s not implemented, returning nil\n", line.c_str());
    const std::uint64_t zero = 0;
    msg<void>(invocation, "setReturnValue:", &zero);
}

bool contains(Rect r, Point p) {
    return p.x >= r.origin.x && p.y >= r.origin.y && p.x < r.origin.x + r.size.width &&
           p.y < r.origin.y + r.size.height;
}

bool is_flipped(Id view) { return view != nullptr && msg<signed char>(view, "isFlipped") != 0; }
// A view whose y axis runs the other way from its superview's (the window's runs up) counts from the top.
bool flips_from_super(Id view) { return is_flipped(view) != is_flipped(S(view).superview); }

Id top_view(Id view) {
    while (S(view).superview != nullptr) view = S(view).superview;
    return view;
}

Id next_responder_of(Id self) {
    State& s = S(self);
    if (s.next_responder != nullptr) return s.next_responder;
    if (s.superview != nullptr) return s.superview;
    return top_view(self) == self && s.window != nullptr && S(s.window).content_view == self ? s.window : nullptr;
}

Id responder_next(Id self, Sel) { return next_responder_of(self); }
// Walks the responder chain to the first object that implements the action.
// Without key bindings or input methods: a key's printable text goes to insertText:, the rest is left to the caller.
void responder_interpret(Id self, Sel, Id events) {
    const std::vector<Id>* list = array_items(events);
    if (list == nullptr) return;
    const bool ranged = responds(self, "insertText:replacementRange:");
    if (!ranged && !responds(self, "insertText:")) return;
    for (Id event : *list) {
        std::u16string chars = utf16_of(msg(event, "characters"));
        const bool printable = !chars.empty() && std::all_of(chars.begin(), chars.end(), [](char16_t c) {
            return c >= 0x20 && c != 0x7f && (c < 0xf700 || c > 0xf8ff);
        });
        if (!printable) continue;
        Id text = string_from(std::move(chars));
        if (ranged)
            msg<void>(self, "insertText:replacementRange:", text, NSRange{0x7fffffffffffffff, 0});
        else
            msg<void>(self, "insertText:", text);
    }
}
signed char responder_try_to_perform(Id self, Sel, Sel action, Id argument) {
    for (Id target = self; target != nullptr; target = next_responder_of(target)) {
        if (responds(target, action)) {
            msg<void, Id>(target, action, argument);
            return 1;
        }
    }
    return 0;
}
void responder_set_next(Id self, Sel, Id next) { S(self).next_responder = next; }
signed char responder_no(Id, Sel) { return 0; }
signed char responder_yes(Id, Sel) { return 1; }
void forward_event(Id self, Sel cmd, Id event) {
    if (Id next = next_responder_of(self)) objc::send<void>(next, cmd, event);
}
void ignore(Id, Sel) {}
void ignore_object(Id, Sel, Id) {}

Rect view_frame(Id self, Sel) { return S(self).frame; }
Rect view_bounds(Id self, Sel) {
    const State& s = S(self);
    return rect_of(s.bounds.origin.x, s.bounds.origin.y, s.frame.size.width, s.frame.size.height);
}
// One axis of -resizeWithOldSuperviewSize:. The change is shared by the
// parts the mask lets grow, in proportion to their sizes.
void resize_axis(double& origin, double& size, double old_extent, double delta, std::uint64_t mask, std::uint64_t low,
                 std::uint64_t grow, std::uint64_t high) {
    const double parts[3] = {
        (mask & low) != 0 ? std::max(origin, 0.0) : 0, (mask & grow) != 0 ? std::max(size, 0.0) : 0,
        (mask & high) != 0 ? std::max(old_extent - origin - size, 0.0) : 0};
    const int flexible = ((mask & low) != 0) + ((mask & grow) != 0) + ((mask & high) != 0);
    if (flexible == 0) return;
    const double total = parts[0] + parts[1] + parts[2];
    const auto share = [&](int i, std::uint64_t bit) {
        if ((mask & bit) == 0) return 0.0;
        return total > 0 ? delta * parts[i] / total : delta / flexible;
    };
    origin += share(0, low);
    size = std::max(size + share(1, grow), 0.0);
}

// AppKit's default for autoresizesSubviews is YES.
bool resizes_subviews(Id view) {
    const char* key = intern_key("autoresizesSubviews");
    for (const auto& entry : S(view).slots) {
        if (entry.first == key) return entry.second.v[0] != 0;
    }
    return true;
}

void resize_subviews(Id self, Size old) {
    const Size now = S(self).frame.size;
    if (!resizes_subviews(self)) return;
    const std::vector<Id> subviews = S(self).subviews;
    for (Id sub : subviews) {
        const auto mask = static_cast<std::uint64_t>(number_prop(sub, "autoresizingMask"));
        Rect frame = S(sub).frame;
        resize_axis(frame.origin.x, frame.size.width, old.width, now.width - old.width, mask, 1, 2, 4);
        resize_axis(frame.origin.y, frame.size.height, old.height, now.height - old.height, mask, 8, 16, 32);
        msg<void>(sub, "setFrame:", frame);
    }
}

// A view moved, hid, or came or went since the Metal layers' surfaces last followed.
std::atomic<bool> g_views_changed{false};
void views_changed() { g_views_changed.store(true, std::memory_order_relaxed); }
void redraw_from_scratch(Id window);
void mark_dirty(Id window);

void mark_view_dirty(Id view) {
    S(view).layer_dirty = true;
    mark_dirty(S(view).window);
}

void view_set_frame(Id self, Sel, Rect frame) {
    State& s = S(self);
    const Size old = s.frame.size;
    const Point from = s.frame.origin;
    s.frame = frame;
    s.bounds.size = frame.size;
    const bool resized = old.width != frame.size.width || old.height != frame.size.height;
    if (resized) resize_subviews(self, old);
    if (s.window != nullptr && s.window != self) {
        views_changed();
        if (resized || from.x != frame.origin.x || from.y != frame.origin.y) redraw_from_scratch(s.window);
        gl_view_changed(self);
        if (resized) mark_view_dirty(self);
        if (resized) msg<void>(self, "updateTrackingAreas");
    }
}
void view_set_bounds(Id self, Sel, Rect bounds) { S(self).bounds = bounds; }
void view_set_origin(Id self, Sel, Point p) {
    Rect r = S(self).frame;
    r.origin = p;
    view_set_frame(self, nullptr, r);
}
void view_set_size(Id self, Sel, Size size) {
    Rect r = S(self).frame;
    r.size = size;
    view_set_frame(self, nullptr, r);
}
Id view_init_frame(Id self, Sel, Rect frame) {
    view_set_frame(self, nullptr, frame);
    return self;
}
Id view_superview(Id self, Sel) { return S(self).superview; }
Id view_window(Id self, Sel) { return S(self).window; }
Id view_subviews(Id self, Sel) { return array_from(S(self).subviews); }

void set_first_responder(Id window, Id responder);

void attach_window(Id view, Id window) {
    const bool changed = S(view).window != window;
    if (changed) msg<void>(view, "willChangeValueForKey:", constant_string("window"));
    if (changed) redraw_from_scratch(S(view).window), redraw_from_scratch(window);
    S(view).window = window;
    if (S(view).layer_dirty) mark_dirty(window);
    views_changed();
    // Qt frees the window behind a view it removes, so a removed view must not be asked for its caret.
    if (Id held_by = S(view).responder_of; changed && held_by != nullptr && held_by != window && host_displays()) {
        set_first_responder(held_by, held_by);
        text_input_focus_changed();
    }
    if (changed) msg<void>(view, "didChangeValueForKey:", constant_string("window"));
    for (Id sub : S(view).subviews) attach_window(sub, window);
    if (responds(view, "viewDidMoveToWindow")) msg<void>(view, "viewDidMoveToWindow");
    if (changed && window != nullptr) msg<void>(view, "updateTrackingAreas");
}

void view_detach(Id self) {
    State& s = S(self);
    if (s.superview == nullptr) return;
    auto& siblings = S(s.superview).subviews;
    siblings.erase(std::remove(siblings.begin(), siblings.end(), self), siblings.end());
    s.superview = nullptr;
    if (s.window != nullptr) attach_window(self, nullptr);
    objc::release(self);
}

void view_add_subview(Id self, Sel, Id sub) {
    if (sub == nullptr || sub == self) return;
    Id window = S(self).window;
    const bool moves_within = host_displays() && window != nullptr && S(sub).window == window;
    Id responder = moves_within ? S(window).first_responder : nullptr;
    if (S(sub).superview != nullptr) {
        objc::retain(sub);
        view_detach(sub);
    } else {
        objc::retain(sub);
    }
    S(sub).superview = self;
    S(self).subviews.push_back(sub);
    if (window != nullptr) attach_window(sub, window);
    // Moving within its window, as Qt does to raise a view, keeps the focus.
    if (responder != nullptr && S(window).first_responder != responder) {
        set_first_responder(window, responder);
        text_input_focus_changed();
    }
}

void view_add_subview_positioned(Id self, Sel, Id sub, std::int64_t position, Id relative) {
    if (sub == nullptr || sub == self) return;
    view_add_subview(self, nullptr, sub);
    auto& list = S(self).subviews;
    list.pop_back();
    auto at = relative == nullptr ? (position < 0 ? list.begin() : list.end())
                                  : std::find(list.begin(), list.end(), relative);
    if (relative != nullptr && at != list.end() && position > 0) ++at;
    list.insert(at, sub);
    redraw_from_scratch(S(self).window);
}

void view_remove(Id self, Sel) { view_detach(self); }

// The top view sits at the window's origin.
Point to_window(Id view, Point p) {
    for (Id v = view; v != nullptr; v = S(v).superview) {
        const Rect& f = S(v).frame;
        if (flips_from_super(v)) p.y = f.size.height - p.y;
        if (S(v).superview == nullptr) break;
        p.x += f.origin.x;
        p.y += f.origin.y;
    }
    return p;
}
Point from_window(Id view, Point p) {
    if (view == nullptr) return p;
    const Rect& f = S(view).frame;
    if (S(view).superview != nullptr) {
        p = from_window(S(view).superview, p);
        p.x -= f.origin.x;
        p.y -= f.origin.y;
    }
    if (flips_from_super(view)) p.y = f.size.height - p.y;
    return p;
}
Point view_convert_point_from(Id self, Sel, Point p, Id from) {
    return from_window(self, from == nullptr ? p : to_window(from, p));
}
Point view_convert_point_to(Id self, Sel, Point p, Id to) {
    const Point in_window = to_window(self, p);
    return to == nullptr ? in_window : from_window(to, in_window);
}
// Between a flipped view and one that isn't, the origin is the rectangle's other horizontal edge.
Rect converted(Point origin, Point far, const Rect& r) { return {{origin.x, std::min(origin.y, far.y)}, r.size}; }
Rect view_convert_rect_from(Id self, Sel, Rect r, Id from) {
    if (!host_displays()) return {view_convert_point_from(self, nullptr, r.origin, from), r.size};
    const Point far{r.origin.x + r.size.width, r.origin.y + r.size.height};
    return converted(view_convert_point_from(self, nullptr, r.origin, from),
                     view_convert_point_from(self, nullptr, far, from), r);
}
Rect view_convert_rect_to(Id self, Sel, Rect r, Id to) {
    if (!host_displays()) return {view_convert_point_to(self, nullptr, r.origin, to), r.size};
    const Point far{r.origin.x + r.size.width, r.origin.y + r.size.height};
    return converted(view_convert_point_to(self, nullptr, r.origin, to), view_convert_point_to(self, nullptr, far, to),
                     r);
}
double scale_of(Id view) {
    Id window = S(view).window;
    // Roblox caches the scale before it attaches the render view.
    return window != nullptr ? msg<double>(window, "backingScaleFactor") : appkit_backend().window_scale(0);
}
Rect view_rect_to_backing(Id self, Sel, Rect r) {
    const double k = scale_of(self);
    return rect_of(r.origin.x * k, r.origin.y * k, r.size.width * k, r.size.height * k);
}
Size view_size_to_backing(Id self, Sel, Size s) {
    const double k = scale_of(self);
    return Size{s.width * k, s.height * k};
}
Id view_animator(Id self, Sel) { return self; }
void view_set_layer(Id self, Sel, Id layer) {
    if (Id old = object_prop(self, "layer")) S(old).layer_host = nullptr;
    set_object_prop(self, "layer", layer);
    if (layer == nullptr) return;
    S(layer).layer_host = self;
    mark_view_dirty(self);
}

void view_add_tracking_area(Id self, Sel, Id area) {
    auto& areas = S(self).tracking_areas;
    if (area == nullptr || std::find(areas.begin(), areas.end(), area) != areas.end()) return;
    objc::retain(area);
    areas.push_back(area);
}

void view_remove_tracking_area(Id self, Sel, Id area) {
    auto& areas = S(self).tracking_areas;
    const auto at = std::find(areas.begin(), areas.end(), area);
    if (at == areas.end()) return;
    areas.erase(at);
    objc::release(area);
}

Id view_tracking_areas(Id self, Sel) { return array_from(S(self).tracking_areas); }

// The point is in the superview's coordinates; the topmost subview that takes it wins.
Id view_hit_test_message(Id self, Sel, Point p) {
    if (msg<signed char>(self, "isHidden") != 0) return nullptr;
    const State& s = S(self);
    const Rect& f = s.frame;
    if (p.x < f.origin.x || p.y < f.origin.y || p.x >= f.origin.x + f.size.width || p.y >= f.origin.y + f.size.height) {
        return nullptr;
    }
    const double y = flips_from_super(self) ? f.origin.y + f.size.height - p.y : p.y - f.origin.y;
    const Point local{p.x - f.origin.x + s.bounds.origin.x, y + s.bounds.origin.y};
    const std::vector<Id> subviews = s.subviews;
    for (auto it = subviews.rbegin(); it != subviews.rend(); ++it) {
        if (Id hit = msg<Id, Point>(*it, "hitTest:", local)) return hit;
    }
    return self;
}

bool view_hidden(Id view) { return number_prop(view, "hidden") != 0; }
signed char view_hidden_or_ancestor(Id self, Sel) {
    for (Id view = self; view != nullptr; view = S(view).superview) {
        if (view_hidden(view)) return 1;
    }
    return 0;
}
// Everything in `view` that shows when it does, itself included.
void collect_shown(Id view, std::vector<Id>& out) {
    out.push_back(objc::retain(view));
    for (Id sub : S(view).subviews) {
        if (!view_hidden(sub)) collect_shown(sub, out);
    }
}
void view_set_hidden(Id self, Sel, signed char hidden) {
    const bool changed = view_hidden(self) != (hidden != 0);
    if (changed) redraw_from_scratch(S(self).window);
    set_number_prop(self, "hidden", hidden != 0 ? 1 : 0);
    views_changed();
    Id parent = S(self).superview;
    if (!changed || !host_displays() || (parent != nullptr && view_hidden_or_ancestor(parent, nullptr) != 0)) return;
    std::vector<Id> views;
    collect_shown(self, views);
    const char* selector = hidden != 0 ? "viewDidHide" : "viewDidUnhide";
    for (Id view : views) {
        if (hidden == 0) mark_view_dirty(view);
        if (responds(view, selector)) msg<void>(view, selector);
        objc::release(view);
    }
}
// The view's frame in points from its window's top-left.
bool view_place(Id view, Rect& out) {
    if (view == nullptr || S(view).window == nullptr || view_hidden_or_ancestor(view, nullptr) != 0) return false;
    // to_window takes points from the frame's corner, without the bounds origin.
    const Size size = S(view).frame.size;
    const Point a = to_window(view, {0, 0});
    const Point b = to_window(view, {size.width, size.height});
    // to_window counts up from the top view's bottom edge.
    const double height = S(top_view(view)).frame.size.height;
    out.origin = {std::min(a.x, b.x), height - std::max(a.y, b.y)};
    out.size = {std::abs(b.x - a.x), std::abs(b.y - a.y)};
    return out.size.width > 0 && out.size.height > 0;
}

// ---- Drawing: AppKit's display cycle, for views that draw in drawRect: (Qt's widget windows). Each window draws
// into a canvas of its content's size in pixels, shown on the window's own surface under its Metal layers.

struct Canvas {
    std::vector<std::uint32_t> pixels;  // Premultiplied ARGB.
    int width = 0, height = 0;
    double scale = 1;
    bool stale = false;  // Holds drawing from views that have moved or gone.
    bool opaque = true;
    graphics::Damage damage;  // Since it was last shown.
    bool waiting = false;     // To be shown on the next pump.
    std::chrono::steady_clock::time_point shown;

    void damage_all() { damage.Add({0, 0, width, height}); }
};
std::map<Id, Canvas> g_canvases;
std::set<Id> g_dirty_windows;
std::atomic<bool> g_any_dirty{false};
struct Focus {
    Id view;
    Id window;
    Id saved_context;
};
std::vector<Focus> g_focus;

void mark_dirty(Id window) {
    if (window == nullptr) return;
    g_dirty_windows.insert(window);
    g_any_dirty.store(true, std::memory_order_relaxed);
}

void redraw_from_scratch(Id window) {
    const auto canvas = g_canvases.find(window);
    if (canvas == g_canvases.end()) return;
    canvas->second.stale = true;
    mark_dirty(window);
}

void show_all(Id window) {
    if (const auto canvas = g_canvases.find(window); canvas != g_canvases.end()) canvas->second.damage_all();
    mark_dirty(window);
}

std::mutex g_clear_layers_lock;
std::vector<Id> g_clear_layers;  // Metal layers that aren't opaque.

Id layer_window(Id layer) {
    Id view = S(layer).layer_host;
    return view != nullptr ? S(view).window : nullptr;
}

// Studio gives a menu with rounded corners a clear layer, and that counts for the menu's window too.
bool shows_opaque(Id window) {
    if (!host_displays()) return true;
    if (msg<signed char>(window, "isOpaque") == 0) return false;
    if (S(window).popup_of == nullptr) return true;
    const std::lock_guard guard(g_clear_layers_lock);
    return std::ranges::none_of(g_clear_layers, [&](Id layer) { return layer_window(layer) == window; });
}

std::optional<std::uint32_t> solid_color(Id color) {
    if (color == nullptr || msg<double>(color, "alphaComponent") < 1) return std::nullopt;
    std::uint32_t argb = 0xff;
    for (const char* part : {"redComponent", "greenComponent", "blueComponent"}) {
        argb =
            argb << 8 | static_cast<std::uint32_t>(std::lround(std::clamp(msg<double>(color, part), 0.0, 1.0) * 255));
    }
    return argb;
}

// What a window shows where its views draw nothing.
std::uint32_t background(Id window, const Canvas& c) {
    if (host_displays()) {
        if (const auto color = solid_color(msg(window, "backgroundColor"))) return *color;
    }
    return c.opaque ? 0xff000000u : 0;
}

Canvas* canvas_for(Id window) {
    const State& s = S(window);
    if (s.backend_id == 0 || s.content_view == nullptr) return nullptr;
    const double scale = appkit_backend().window_scale(s.backend_id);
    const Size size = S(s.content_view).frame.size;
    const int width = static_cast<int>(std::lround(size.width * scale));
    const int height = static_cast<int>(std::lround(size.height * scale));
    if (width <= 0 || height <= 0) return nullptr;
    Canvas& c = g_canvases[window];
    if (const bool opaque = shows_opaque(window); c.opaque != opaque) {
        c.opaque = opaque;
        redraw_from_scratch(window);
    }
    if (c.width != width || c.height != height) {
        c.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), background(window, c));
        c.width = width;
        c.height = height;
        c.damage.Clear();
        c.damage_all();
    }
    c.scale = scale;
    return &c;
}

// The next pump must not wait for an event before it shows the canvas.
void present_soon(Canvas& canvas) {
    if (std::exchange(canvas.waiting, true)) return;
    g_any_dirty.store(true, std::memory_order_relaxed);
    appkit_backend().wake();
}

// A window that draws its own shadow is clear along its edges.
bool fills_its_edges(const Canvas& c) {
    if (c.opaque) return true;
    const auto solid = [&](int x, int y) {
        return c.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(c.width) +
                        static_cast<std::size_t>(x)] >>
                   24 ==
               0xff;
    };
    return solid(c.width / 2, 0) && solid(c.width / 2, c.height - 1) && solid(0, c.height / 2) &&
           solid(c.width - 1, c.height / 2);
}

// The shadow reaches in under the window's corners, so a fading window has none.
void update_shadow(Id window, const Canvas& c) {
    if (!host_displays()) return;
    State& s = S(window);
    const bool wanted = (s.style_mask & kStyleTitled) == 0 && number_prop(window, "hasShadow") != 0 &&
                        number_prop(window, "alphaValue") == 1 && fills_its_edges(c);
    if (std::exchange(s.shadow, wanted) != wanted) appkit_backend().set_shadow(s.backend_id, wanted);
}

Rect intersect(Rect a, Rect b) {
    const double x0 = std::max(a.origin.x, b.origin.x), y0 = std::max(a.origin.y, b.origin.y);
    const double x1 = std::min(a.origin.x + a.size.width, b.origin.x + b.size.width);
    const double y1 = std::min(a.origin.y + a.size.height, b.origin.y + b.size.height);
    return x1 > x0 && y1 > y0 ? rect_of(x0, y0, x1 - x0, y1 - y0) : Rect{};
}

struct Overlaid {
    Id view;
    Overlay* overlay;
    std::optional<Size> size;
    double scale = 0;
};
std::vector<Overlaid> g_overlays;
Id g_pointer_view = nullptr;  // Only compared.

struct OverlayPlace {
    int x = 0, y = 0;     // The view's top-left in the canvas.
    graphics::Box shown;  // What its ancestors leave of it.
};
std::optional<OverlayPlace> overlay_place(Id view, const Canvas& c) {
    Rect place, shown;
    if (!view_place(view, place) || !view_shown(view, shown)) return std::nullopt;
    const auto pixel = [&](double points) { return static_cast<int>(std::lround(points * c.scale)); };
    return OverlayPlace{
        pixel(place.origin.x),
        pixel(place.origin.y),
        {std::max(pixel(shown.origin.x), 0), std::max(pixel(shown.origin.y), 0),
         std::min(pixel(shown.origin.x + shown.size.width), c.width),
         std::min(pixel(shown.origin.y + shown.size.height), c.height)}};
}

graphics::Box common(graphics::Box a, graphics::Box b) {
    return {std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
}

void paint_overlays(Id window, Canvas& c) {
    for (const Overlaid& o : g_overlays) {
        if (S(o.view).window != window) continue;
        if (o.overlay->picture()) continue;
        const std::optional<OverlayPlace> place = overlay_place(o.view, c);
        if (!place) continue;
        for (const graphics::Box& changed : c.damage.boxes()) {
            const graphics::Box part = common(changed, place->shown);
            if (part.empty()) continue;
            o.overlay->paint(c.pixels.data(), c.width, c.height, place->x, place->y,
                             {part.x0 - place->x, part.y0 - place->y, part.x1 - place->x, part.y1 - place->y});
        }
    }
}

// The window's own surface is under its Metal layers, so a page over one shows on a surface of its own.
void present_overlays(Id window, const Canvas& c) {
    for (const Overlaid& o : g_overlays) {
        if (S(o.view).window != window) continue;
        const std::optional<OverlayPlace> place = overlay_place(o.view, c);
        if (!place || place->shown.empty()) continue;
        const graphics::Box& shown = place->shown;
        graphics::Damage changed;
        for (const graphics::Box& box : c.damage.boxes()) {
            const graphics::Box part = common(box, shown);
            if (!part.empty())
                changed.Add({part.x0 - shown.x0, part.y0 - shown.y0, part.x1 - shown.x0, part.y1 - shown.y0});
        }
        if (const std::optional<Overlay::Picture> own = o.overlay->picture()) {
            const int left = shown.x0 - place->x, top = shown.y0 - place->y;
            const int across = std::min(shown.x1 - shown.x0, own->width - left);
            const int down = std::min(shown.y1 - shown.y0, own->height - top);
            if (own->pixels == nullptr || left < 0 || top < 0 || across <= 0 || down <= 0) continue;
            const auto row = static_cast<std::size_t>(own->width);
            mtl::present_view_pixels(o.view, S(window).backend_id,
                                     own->pixels + static_cast<std::size_t>(top) * row + static_cast<std::size_t>(left),
                                     across, down, row * 4, changed, own->opaque);
            continue;
        }
        const auto width = static_cast<std::size_t>(c.width);
        mtl::present_view_pixels(
            o.view, S(window).backend_id,
            c.pixels.data() + static_cast<std::size_t>(shown.y0) * width + static_cast<std::size_t>(shown.x0),
            shown.x1 - shown.x0, shown.y1 - shown.y0, width * 4, changed, c.opaque);
    }
}

// Views move, hide and change windows in many ways, so each is looked at once a pump.
void follow_overlays() {
    for (std::size_t i = 0; i < g_overlays.size(); ++i) {
        Overlaid& o = g_overlays[i];
        Id window = S(o.view).window;
        Rect place;
        const bool shows =
            window != nullptr && S(window).visible && !S(window).miniaturized && view_place(o.view, place);
        const std::optional<Size> size = shows ? std::optional(place.size) : std::nullopt;
        const double scale = shows ? appkit_backend().window_scale(S(window).backend_id) : o.scale;
        const bool same = size.has_value() == o.size.has_value() && scale == o.scale &&
                          (!size || (size->width == o.size->width && size->height == o.size->height));
        if (same) continue;
        o.size = size, o.scale = scale;
        o.overlay->placed(size, scale);
        if (!size) continue;
        graphics::Damage all;
        all.Add(
            {0, 0, static_cast<int>(std::ceil(size->width * scale)),
             static_cast<int>(std::ceil(size->height * scale))});
        overlay_changed(o.view, all);
    }
}

void present_canvas(Id window) {
    const auto it = g_canvases.find(window);
    if (it == g_canvases.end() || S(window).backend_id == 0) return;
    Canvas& c = it->second;
    c.waiting = false;
    if (!g_overlays.empty()) paint_overlays(window, c);
    update_shadow(window, c);
    switch (mtl::present_window_pixels(S(window).backend_id, c.pixels.data(), c.width, c.height,
                                       static_cast<std::size_t>(c.width) * 4, c.damage, c.opaque)) {
    case graphics::PaintResult::kShown:
        if (!g_overlays.empty()) present_overlays(window, c);
        c.damage.Clear();
        c.shown = std::chrono::steady_clock::now();
        break;
    case graphics::PaintResult::kBusy: present_soon(c); break;
    case graphics::PaintResult::kFailed: {
        static std::once_flag said;
        std::call_once(said, [] { std::fputs("[nightcap] AppKit: a window's drawing could not be shown\n", stderr); });
        break;
    }
    }
}

void push_focus(Id view) {
    const Class contexts = objc::class_named("NSGraphicsContext");
    Id saved = cmsg(contexts, "currentContext");
    if (saved != nullptr) objc::retain(saved);
    Id context = cmsg(contexts, "graphicsContextWithCGContext:flipped:", static_cast<Id>(nullptr),
                      static_cast<signed char>(is_flipped(view) ? 1 : 0));
    cmsg<void>(contexts, "setCurrentContext:", context);
    g_focus.push_back({view, S(view).window, saved});
}
void pop_focus() {
    if (g_focus.empty()) return;
    const Focus top = g_focus.back();
    g_focus.pop_back();
    cmsg<void>(objc::class_named("NSGraphicsContext"), "setCurrentContext:", top.saved_context);
    if (top.saved_context != nullptr) objc::release(top.saved_context);
}

signed char view_lock_focus_if_can_draw(Id self, Sel) {
    if (S(self).window == nullptr || view_hidden_or_ancestor(self, nullptr) != 0) return 0;
    if (canvas_for(S(self).window) == nullptr) return 0;
    push_focus(self);
    return 1;
}
void view_lock_focus(Id self, Sel) { (void)view_lock_focus_if_can_draw(self, nullptr); }
void view_unlock_focus(Id self, Sel) {
    if (!g_focus.empty() && g_focus.back().view == self) pop_focus();
}
void view_set_needs_display(Id self, Sel, signed char needs) {
    if (needs != 0) mark_view_dirty(self);
}
void view_set_needs_display_in(Id self, Sel, Rect) { mark_view_dirty(self); }
void view_display(Id self, Sel) { mark_view_dirty(self); }
// Qt flushes each widget it repaints. The first shows at once, for a client that doesn't pump while it loads; those
// right behind it show together.
void window_flush(Id self, Sel) {
    constexpr std::chrono::milliseconds kTogether{8};
    const auto canvas = g_canvases.find(self);
    if (canvas == g_canvases.end()) return;
    if (std::chrono::steady_clock::now() - canvas->second.shown < kTogether) {
        present_soon(canvas->second);
    } else {
        present_canvas(self);
    }
}
// sRGB until set. Qt copies its widgets' pixels into this space before drawing them, and draws nothing
// without one.
Id window_color_space(Id self, Sel) {
    Id set = object_prop(self, "colorSpace");
    return set != nullptr ? set : cmsg(objc::class_named("NSColorSpace"), "sRGBColorSpace");
}

// A view drawn by drawRect: is one whose class replaces NSView's and has no layer to show instead.
bool draws_itself(Id view) {
    static const Sel draw = objc::sel_register("drawRect:");
    static const objc::Imp base = objc::find_imp(objc::class_named("NSView"), draw);
    return msg(view, "layer") == nullptr && objc::find_imp(objc::class_of(view), draw) != base;
}
bool tree_draws(Id view) {
    if (view == nullptr || view_hidden(view)) return false;
    if (draws_itself(view)) return true;
    return std::ranges::any_of(S(view).subviews, tree_draws);
}
// One drawing of a whole window, its views from the bottom up.
struct Pass {
    struct Drawn {
        Id view;
        graphics::Box place;  // In pixels.
        std::size_t over;     // Where the solid views above it start in `solid`.
        bool expected_solid, solid;
    };
    std::vector<Drawn> views;
    std::vector<graphics::Box> solid;

    Drawn* find(Id view) {
        const auto at = std::ranges::find(views, view, &Drawn::view);
        return at != views.end() ? &*at : nullptr;
    }
    bool as_expected() const {
        return std::ranges::none_of(views, [](const Drawn& v) { return v.expected_solid && !v.solid; });
    }
};
Pass* g_pass = nullptr;
// Puts the outer pass back even if a view's drawing throws.
struct PassScope {
    Pass* const outer;
    explicit PassScope(Pass& pass) : outer(std::exchange(g_pass, &pass)) {}
    ~PassScope() { g_pass = outer; }
    PassScope(const PassScope&) = delete;
    PassScope& operator=(const PassScope&) = delete;
};

void plan_pass(Id view, const Canvas& c, bool skip_covered, Pass& pass) {
    if (view == nullptr || view_hidden(view)) return;
    if (Rect place; draws_itself(view) && view_place(view, place)) {
        const auto pixel = [&](double points, int most) {
            return static_cast<int>(std::clamp(std::round(points * c.scale), 0.0, double(most)));
        };
        const graphics::Box box{
            pixel(place.origin.x, c.width), pixel(place.origin.y, c.height),
            pixel(place.origin.x + place.size.width, c.width), pixel(place.origin.y + place.size.height, c.height)};
        const bool solid = skip_covered && S(view).solid && !box.empty();
        if (solid) pass.solid.push_back(box);
        pass.views.push_back({view, box, pass.solid.size(), solid, false});
    }
    for (Id sub : S(view).subviews) plan_pass(sub, c, skip_covered, pass);
}

// True if any view drew.
bool draw_tree(Id view) {
    if (view == nullptr || view_hidden(view)) return false;
    bool drew = false;
    if (draws_itself(view)) {
        perf::TraceScope trace(perf::ActiveProfileTrace(), "draw view", "window");
        if (Rect place; perf::ActiveProfileTrace() != nullptr && view_place(view, place)) {
            trace.Arg("x", static_cast<std::int64_t>(place.origin.x));
            trace.Arg("y", static_cast<std::int64_t>(place.origin.y));
            trace.Arg("width", static_cast<std::int64_t>(place.size.width));
            trace.Arg("height", static_cast<std::int64_t>(place.size.height));
        }
        if (Pass::Drawn* const drawn = g_pass != nullptr ? g_pass->find(view) : nullptr) {
            drawn->solid = S(view).solid = false;
        }
        push_focus(view);
        msg<void>(view, "drawRect:", S(view).bounds);
        pop_focus();
        drew = true;
    }
    for (Id sub : std::vector<Id>(S(view).subviews)) drew = draw_tree(sub) || drew;
    return drew;
}

void collect_dirty_layers(Id view, std::vector<Id>& out) {
    if (view == nullptr || view_hidden(view)) return;
    if (S(view).layer_dirty && msg(view, "layer") != nullptr) {
        S(view).layer_dirty = false;
        if (responds(view, "displayLayer:")) out.push_back(objc::retain(view));
    }
    for (Id sub : S(view).subviews) collect_dirty_layers(sub, out);
}
// A view with a layer draws when it is told to display it. Qt counts the view as shown from then on, and until then
// takes the pointer over it to be over its parent.
void display_layers(Id window) {
    std::vector<Id> views;
    collect_dirty_layers(S(window).content_view, views);
    for (Id view : views) {
        if (Id layer = msg(view, "layer")) msg<void>(view, "displayLayer:", layer);
        objc::release(view);
    }
}

// The bounds, clipped by every ancestor's bounds.
Rect view_visible_rect(Id self, Sel) {
    Rect visible = S(self).bounds;
    for (Id up = S(self).superview; up != nullptr; up = S(up).superview) {
        visible = intersect(visible, msg<Rect, Rect, Id>(self, "convertRect:fromView:", S(up).bounds, up));
    }
    return visible;
}
void view_rects_being_drawn(Id self, Sel, const Rect** rects, std::int64_t* count) {
    static thread_local Rect drawn;
    drawn = view_visible_rect(self, nullptr);
    if (rects != nullptr) *rects = &drawn;
    if (count != nullptr) *count = 1;
}
Id view_focus_view(Class, Sel) { return g_focus.empty() ? nullptr : g_focus.back().view; }

void view_register_dragged(Id self, Sel, Id types) { set_object_prop(self, "registeredDraggedTypes", types); }
Id view_registered_dragged(Id self, Sel) { return object_prop(self, "registeredDraggedTypes"); }
void view_unregister_dragged(Id self, Sel) { set_object_prop(self, "registeredDraggedTypes", nullptr); }

void view_discard_cursor_rects(Id self, Sel) {
    auto& cursors = S(self).cursor_rects;
    for (Id cursor : cursors) objc::release(cursor);
    cursors.clear();
}

void view_add_cursor_rect(Id self, Sel, Rect, Id cursor) {
    if (cursor == nullptr) return;
    S(self).cursor_rects.push_back(objc::retain(cursor));
}

void trace_view_cursor(Id window, Id view) {
    perf::TraceWriter* const writer = perf::ActiveProfileTrace();
    if (writer == nullptr || view == nullptr) return;
    const auto number = [](Id object) { return static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(object)); };
    const Id cursor = responds(view, "cursor") ? msg(view, "cursor") : nullptr;
    const Id content = S(window).content_view;
    const Id under = content != nullptr
                         ? msg<Id, Point>(content, "hitTest:", msg<Point>(window, "mouseLocationOutsideOfEventStream"))
                         : nullptr;
    perf::TraceScope trace(writer, "view cursor", "cursor");
    trace.Arg("window", S(window).backend_id);
    trace.Arg("view", number(view));
    trace.Arg("under pointer", number(under));
    trace.Arg("shape", cursor != nullptr ? static_cast<std::int64_t>(number_prop(cursor, "shape")) : -1);
}

// No view had a cursor of its own.
void window_cursor_update(Id, Sel, Id) { msg<void>(cmsg(objc::class_named("NSCursor"), "arrowCursor"), "set"); }

void window_invalidate_cursor_rects(Id self, Sel, Id view) {
    trace_view_cursor(self, view);
    if (view == nullptr || !responds(view, "resetCursorRects")) return;
    msg<void>(view, "resetCursorRects");
    const std::vector<Id>& cursors = S(view).cursor_rects;
    if (!cursors.empty() && self == key_window()) msg<void>(cursors.back(), "set");
}

void set_first_responder(Id window, Id responder) {
    Id& held = S(window).first_responder;
    if (held != nullptr && held != window) S(held).responder_of = nullptr;
    held = responder;
    if (responder == nullptr || responder == window) return;
    Id& owner = S(responder).responder_of;
    if (owner != nullptr) S(owner).first_responder = owner;
    owner = window;
}

void view_dealloc(Id self, Sel) {
    if (Id window = S(self).responder_of) set_first_responder(window, window);
    for (Id sub : S(self).subviews) S(sub).superview = nullptr;
    forget_drag_target(self);
    view_set_layer(self, nullptr, nullptr);
    ak_dealloc(self, nullptr);
}

}  // namespace

State::~State() {
    for (auto& entry : slots) {
        if (entry.second.obj != nullptr) objc::release(entry.second.obj);
    }
    for (auto& link : links) objc::weak_store(&link.second, nullptr);
    for (Id sub : subviews) objc::release(sub);
    if (content_view != nullptr) objc::release(content_view);
    for (Id monitor : monitors) objc::release(monitor);
    for (Id area : tracking_areas) objc::release(area);
    for (Id cursor : cursor_rects) objc::release(cursor);
}

State& S(Id self) {
    void*& slot = state_slot(self);
    if (slot == nullptr) slot = static_cast<Obj*>(new State);
    return *static_cast<State*>(static_cast<Obj*>(slot));
}

void add_fallback(Builder& builder) {
    builder.method("methodSignatureForSelector:", fallback_signature)
        .method("forwardInvocation:", fallback_forward)
        .cmethod("methodSignatureForSelector:", fallback_signature)
        .cmethod("forwardInvocation:", fallback_forward);
}

void ak_dealloc(Id self, Sel) {
    text_input_forget(self);
    kvo_forget(self);
    if (void* slot = state_slot(self)) delete static_cast<Obj*>(slot);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

void define_props(Builder& b, std::initializer_list<Prop> props) {
    for (const Prop& p : props) {
        const std::string setter = setter_name(p.name);
        const char* getter = p.getter != nullptr ? p.getter : p.name;
        keys()[objc::sel_register(setter.c_str())] = intern_key(p.name);
        keys()[objc::sel_register(getter)] = intern_key(p.name);
        switch (p.kind) {
        case 'b': b.method(getter, get_b).method(setter.c_str(), set_b); break;
        case 'i': b.method(getter, get_i).method(setter.c_str(), set_i); break;
        case 'd': b.method(getter, get_d).method(setter.c_str(), set_d); break;
        case '@': b.method(getter, get_o).method(setter.c_str(), set_o); break;
        case 'w': b.method(getter, get_w).method(setter.c_str(), set_w); break;
        case 'r': b.method(getter, get_r).method(setter.c_str(), set_r); break;
        case 's': b.method(getter, get_s).method(setter.c_str(), set_s); break;
        case 'p': b.method(getter, get_p).method(setter.c_str(), set_p); break;
        case 'e': b.method(getter, get_e).method(setter.c_str(), set_e); break;
        default: break;
        }
    }
}

const char* intern_key(std::string_view key) {
    struct Hash {
        using is_transparent = void;
        std::size_t operator()(std::string_view text) const { return std::hash<std::string_view>{}(text); }
    };
    struct Recent {
        const char* from = nullptr;
        const char* interned = nullptr;
    };
    thread_local std::array<Recent, 256> recent{};
    Recent& hit = recent[(reinterpret_cast<std::uintptr_t>(key.data()) * 0x9E3779B97F4A7C15ULL) >> 56];
    if (hit.from == key.data() && std::string_view(hit.interned) == key) return hit.interned;
    static std::mutex mutex;
    static std::unordered_set<std::string, Hash, std::equal_to<>> table;
    const std::lock_guard guard(mutex);
    auto found = table.find(key);
    if (found == table.end()) found = table.emplace(key).first;
    hit = {key.data(), found->c_str()};
    return found->c_str();
}

Slot& slot_in(State& state, const char* interned_key) {
    for (auto& entry : state.slots) {
        if (entry.first == interned_key) return entry.second;
    }
    if (state.slots.empty()) state.slots.reserve(8);
    return state.slots.emplace_back(interned_key, Slot{}).second;
}

Slot& slot(Id self, const char* key) { return slot_in(S(self), intern_key(key)); }
Id object_prop(Id self, const char* key) { return slot(self, key).obj; }
void set_object_prop(Id self, const char* key, Id value) {
    if (value != nullptr) objc::retain(value);
    Slot& s = slot(self, key);
    const Id old = s.obj;
    s.obj = value;
    if (old != nullptr) objc::release(old);
}
Id link_prop(Id self, const char* key) {
    if (!host_displays()) return object_prop(self, key);
    auto& links = S(self).links;
    const auto link = std::ranges::find(links, intern_key(key), &std::pair<const char*, Id>::first);
    return link != links.end() ? keep(objc::weak_load_retained(&link->second)) : nullptr;
}
void set_link_prop(Id self, const char* key, Id value) {
    if (!host_displays()) return set_object_prop(self, key, value);
    auto& links = S(self).links;
    const char* const name = intern_key(key);
    auto link = std::ranges::find(links, name, &std::pair<const char*, Id>::first);
    if (link == links.end()) {
        links.emplace_front(name, nullptr);
        link = links.begin();
    }
    objc::weak_store(&link->second, value);
}
double number_prop(Id self, const char* key) { return slot(self, key).v[0]; }
void set_number_prop(Id self, const char* key, double value) { slot(self, key).v[0] = value; }

Id notification_name(const char* name) { return constant_string(name); }

void post(const char* name, Id object) {
    Id center = cmsg(g_classes.notification_center, "defaultCenter");
    msg<void>(center, "postNotificationName:object:", notification_name(name), object);
}

bool responds(Id object, const char* selector) {
    return object != nullptr && msg<signed char>(object, "respondsToSelector:", objc::sel_register(selector)) != 0;
}

void tell_delegate(Id owner, const char* selector, Id argument) {
    Id delegate = S(owner).delegate;
    if (delegate != nullptr && responds(delegate, selector)) msg<void>(delegate, selector, argument);
}

Id window_for_backend(int backend_id) {
    const auto it = windows_by_backend().find(backend_id);
    return it == windows_by_backend().end() ? nullptr : it->second;
}
int layer_backend_window(Id layer) {
    Id window = layer_window(layer);
    return window != nullptr ? S(window).backend_id : 0;
}
bool layer_window_opaque(Id layer) {
    Id window = layer_window(layer);
    return window == nullptr || shows_opaque(window);
}
void note_layer_opaque(Id layer, bool opaque) {
    {
        const std::lock_guard guard(g_clear_layers_lock);
        if (std::ranges::contains(g_clear_layers, layer) != opaque) return;
        std::erase(g_clear_layers, layer);
        if (!opaque) g_clear_layers.push_back(layer);
    }
    if (Id window = layer_window(layer)) redraw_from_scratch(window);
}
bool layer_place(Id layer, Rect& out) { return view_place(S(layer).layer_host, out); }
int view_backend_window(Id view) {
    Id window = S(view).window;
    return window != nullptr ? S(window).backend_id : 0;
}
bool view_shown(Id view, Rect& out) {
    if (!view_place(view, out)) return false;
    for (Id up = S(view).superview; up != nullptr; up = S(up).superview) {
        Rect around;
        if (!view_place(up, around)) return false;
        out = intersect(out, around);
    }
    return out.size.width > 0 && out.size.height > 0;
}

std::vector<std::size_t> layer_depth(Id layer) { return view_depth(S(layer).layer_host); }
std::vector<std::size_t> view_depth(Id view) {
    std::vector<std::size_t> depth;
    for (; view != nullptr && S(view).superview != nullptr; view = S(view).superview) {
        const std::vector<Id>& siblings = S(S(view).superview).subviews;
        depth.push_back(static_cast<std::size_t>(std::ranges::find(siblings, view) - siblings.begin()));
    }
    std::ranges::reverse(depth);
    return depth;
}

void set_overlay(Id view, Overlay* overlay) {
    std::erase_if(g_overlays, [&](const Overlaid& o) { return o.view == view; });
    if (overlay != nullptr) {
        g_overlays.push_back({view, overlay, std::nullopt, 0});
        return;
    }
    if (g_pointer_view == view) g_pointer_view = nullptr;
    mtl::drop_view_pixels(view);
    redraw_from_scratch(S(view).window);
}

bool shows_overlay(int window) {
    return std::ranges::any_of(
        g_overlays, [&](const Overlaid& o) { return o.size.has_value() && view_backend_window(o.view) == window; });
}

void overlay_changed(Id view, const graphics::Damage& damage) {
    Id window = S(view).window;
    if (window == nullptr || !S(window).visible) return;
    Canvas* const c = canvas_for(window);
    const std::optional<OverlayPlace> place = c != nullptr ? overlay_place(view, *c) : std::nullopt;
    if (!place) return;
    for (const graphics::Box& box : damage.boxes()) {
        const graphics::Box part =
            common({box.x0 + place->x, box.y0 + place->y, box.x1 + place->x, box.y1 + place->y}, place->shown);
        if (!part.empty()) c->damage.Add(part);
    }
    if (!c->damage.empty()) present_soon(*c);
}

void note_pointer_view(Id view) {
    if (g_overlays.empty() || std::exchange(g_pointer_view, view) == view) return;
    for (const Overlaid& o : g_overlays) {
        if (o.view != view) o.overlay->pointer_left();
    }
}

void note_keyboard_layout() {
    forget_keyboard_layout();
    for (const Overlaid& o : g_overlays) o.overlay->keyboard_layout_changed();
}

void draw_background(Id window, Canvas& canvas) {
    std::ranges::fill(canvas.pixels, background(window, canvas));
    canvas.damage_all();
}

// Studio stacks many views of nearly the window's size, so what solid views cover isn't drawn. If one of them turns
// out not to be solid this time, all is drawn again.
bool draw_views(Id window) {
    if (!host_displays()) return draw_tree(S(window).content_view);
    bool drew = false;
    for (const bool skip_covered : {true, false}) {
        const auto canvas = g_canvases.find(window);
        if (canvas == g_canvases.end()) return drew;
        if (!skip_covered) draw_background(window, canvas->second);
        Pass pass;
        plan_pass(S(window).content_view, canvas->second, skip_covered, pass);
        const PassScope scope(pass);
        drew = draw_tree(S(window).content_view) || drew;
        if (pass.as_expected()) break;
    }
    return drew;
}

void display_dirty_windows() {
    follow_title_buttons(g_views_changed.load(std::memory_order_relaxed));
    if (!g_overlays.empty()) follow_overlays();
    if (g_views_changed.load(std::memory_order_relaxed)) {
        g_views_changed.store(false, std::memory_order_relaxed);
        mtl::sync_layers();
    }
    if (!g_any_dirty.load(std::memory_order_relaxed)) return;
    g_any_dirty.store(false, std::memory_order_relaxed);
    const std::set<Id> windows = std::exchange(g_dirty_windows, {});
    if (host_displays()) {
        for (Id window : windows) {
            if (std::ranges::contains(all_windows(), window) && S(window).visible) display_layers(window);
        }
    }
    for (Id window : windows) {
        if (!std::ranges::contains(all_windows(), window) || !S(window).visible) continue;
        const auto held = g_canvases.find(window);
        const bool stale = held != g_canvases.end() && held->second.stale;
        // No canvas for a window whose views all present through layers.
        if (!stale && !tree_draws(S(window).content_view)) continue;
        Canvas* const canvas = canvas_for(window);
        if (canvas == nullptr) continue;
        perf::TraceScope trace(perf::ActiveProfileTrace(), "draw window", "window");
        trace.Arg("window", S(window).backend_id);
        if (std::exchange(canvas->stale, false)) {
            draw_background(window, *canvas);
        }
        if (draw_views(window) || stale) present_canvas(window);
    }
    std::vector<Id> waiting;
    for (const auto& [window, canvas] : g_canvases) {
        if (canvas.waiting) waiting.push_back(window);
    }
    std::ranges::for_each(waiting, present_canvas);
}

void note_drawn(const graphics::Box& box, bool solid) {
    Pass::Drawn* const drawn = g_pass != nullptr && !g_focus.empty() ? g_pass->find(g_focus.back().view) : nullptr;
    if (drawn == nullptr || (solid && !box.contains(drawn->place))) return;
    drawn->solid = solid;
    S(drawn->view).solid = solid;
}

std::optional<FocusTarget> focus_target() {
    if (g_focus.empty()) return std::nullopt;
    const Focus& f = g_focus.back();
    const auto canvas = g_canvases.find(f.window);
    Rect place;
    if (canvas == g_canvases.end() || !view_place(f.view, place)) return std::nullopt;
    Canvas& c = canvas->second;
    FocusTarget target{c.pixels.data(), c.width, c.height, c.scale, place, is_flipped(f.view), &c.damage, {}};
    if (host_displays() && f.view == S(f.window).content_view) target.under = background(f.window, c);
    if (const Pass::Drawn* const drawn = g_pass != nullptr ? g_pass->find(f.view) : nullptr) {
        target.over = std::span(g_pass->solid).subspan(drawn->over);
    }
    return target;
}
Id main_window() { return g_main_window; }
Id key_window() { return g_key_window; }
const std::vector<Id>& open_windows() { return all_windows(); }
bool any_window_visible() {
    return std::any_of(all_windows().begin(), all_windows().end(), [](Id window) { return S(window).visible; });
}

std::vector<appkit::Display> screen_displays(bool fresh) {
    static std::mutex mutex;
    static std::vector<appkit::Display> cached;
    static std::chrono::steady_clock::time_point fetched;
    static const appkit::Backend* source = nullptr;
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(mutex);
    appkit::Backend& backend = appkit_backend();
    if (fresh || cached.empty() || source != &backend || now - fetched >= std::chrono::seconds(1)) {
        cached = backend.displays();
        fetched = now;
        source = &backend;
    }
    return cached;
}

double screen_height() {
    const auto displays = screen_displays();
    return displays.empty() ? 1080 : displays.front().height;
}

Point window_to_screen(Id window, Point p) {
    const Rect& f = S(window).frame;
    return Point{f.origin.x + p.x, f.origin.y + p.y};
}

namespace {

Rect content_rect_for(Rect frame, std::uint64_t mask) {
    frame.size.height -= title_bar_height(mask);
    return frame;
}
Rect frame_rect_for(Rect content, std::uint64_t mask) {
    content.size.height += title_bar_height(mask);
    return content;
}

}

std::optional<Point> key_window_centre() {
    if (g_key_window == nullptr) return std::nullopt;
    const State& s = S(g_key_window);
    const Rect content = content_rect_for(s.frame, s.style_mask);
    return Point{
        content.origin.x + content.size.width / 2, screen_height() - (content.origin.y + content.size.height / 2)};
}

bool is_key_window_centre(double global_x, double global_y) {
    const std::optional<Point> centre = key_window_centre();
    return centre && std::abs(global_x - centre->x) <= 1.5 && std::abs(global_y - centre->y) <= 1.5;
}

namespace {

// The content's top-left, from the main display's.
Point content_corner(const State& s) {
    return {
        s.frame.origin.x, screen_height() - (s.frame.origin.y + s.frame.size.height) + title_bar_height(s.style_mask)};
}
Point backend_origin(const State& s) { return s.popup_of != nullptr ? content_corner(S(s.popup_of)) : Point{}; }

void sync_backend(Id self) {
    const State& s = S(self);
    const Rect content = content_rect_for(s.frame, s.style_mask);
    const Point corner = content_corner(s), origin = backend_origin(s);
    appkit_backend().set_frame(s.backend_id, static_cast<int>(corner.x - origin.x),
                               static_cast<int>(corner.y - origin.y), static_cast<int>(content.size.width),
                               static_cast<int>(content.size.height));
}

// The levels Qt gives menus and drop-downs, and tooltips.
constexpr double kPopUpMenuLevel = 101;
constexpr double kTooltipLevel = 1000;
bool is_tooltip(Id window) { return number_prop(window, "level") >= kTooltipLevel; }
// Studio's File menu is a window at the tooltip level that takes clicks.
bool passes_clicks(Id window) {
    return S(window).popup_of != nullptr && is_tooltip(window) && number_prop(window, "ignoresMouseEvents") != 0;
}

// Studio's floating dock panels draw over their title bar; its ribbon menus have none.
bool is_floating_dock(const State& s) {
    return (s.style_mask & kStyleTitled) != 0 && (s.style_mask & kStyleUtility) != 0;
}

appkit::WindowSpec backend_spec(Id self) {
    const State& s = S(self);
    const Rect content = content_rect_for(s.frame, s.style_mask);
    const Point corner = content_corner(s), origin = backend_origin(s);
    appkit::WindowSpec spec;
    spec.title = s.title;
    spec.width = static_cast<int>(std::max(content.size.width, 1.0));
    spec.height = static_cast<int>(std::max(content.size.height, 1.0));
    spec.x = static_cast<int>(corner.x - origin.x);
    spec.y = static_cast<int>(corner.y - origin.y);
    spec.resizable = (s.style_mask & 8) != 0;
    // Qt's frameless windows are miniaturizable, which draws nothing. The Player keeps its frames.
    spec.borderless = s.own_title_bar || (s.style_mask & (host_displays() ? kStyleTitled : 0xf)) == 0;
    // A window is made for one renderer: Metal's when the client gets a device.
    spec.surface = mtl::shared_device() != nullptr ? appkit::Surface::kVulkan : appkit::Surface::kOpenGl;
    if (s.popup_of != nullptr) {
        spec.popup_of = S(s.popup_of).backend_id;
        spec.tooltip = passes_clicks(self);
        spec.panel = is_floating_dock(s);
    }
    return spec;
}

// Studio gives its title bars its theme's color by making them clear over a window of that color.
void update_title_bar(Id self) {
    const State& s = S(self);
    if (!host_displays() || s.backend_id == 0 || (s.style_mask & kStyleTitled) == 0) return;
    const std::optional<std::uint32_t> color = solid_color(object_prop(self, "backgroundColor"));
    if (!color || number_prop(self, "titlebarAppearsTransparent") == 0) {
        return appkit_backend().set_title_bar(s.backend_id, std::nullopt);
    }
    set_qt_theme_color(*color & 0xffffff);
    appkit_backend().set_title_bar(s.backend_id, *color & 0xffffff);
}
// Studio makes a window's title bar clear over a full-size content view, where it then draws one of its own.
void follow_own_title_bar(Id self) {
    State& s = S(self);
    if (!mac_title_bar_wanted() || !host_displays() || s.own_title_bar || s.popup_of != nullptr) return;
    constexpr std::uint64_t kNeeded = kStyleTitled | kStyleFullSizeContentView;
    if ((s.style_mask & kNeeded) != kNeeded || is_floating_dock(s)) return;
    if (number_prop(self, "titlebarAppearsTransparent") == 0) return;
    s.own_title_bar = true;
    appkit_backend().set_bordered(s.backend_id, false);
    add_title_buttons(self);
}
void window_set_background(Id self, Sel cmd, Id color) {
    const auto before = solid_color(object_prop(self, "backgroundColor"));
    set_o(self, cmd, color);
    if (host_displays() && solid_color(color) != before) {
        redraw_from_scratch(self);
        // Studio colors a new window before it shows. After that, only a theme switch changes the color.
        if (S(self).visible) refresh_qt_widget_colors();
    }
    update_title_bar(self);
}
// Qt turns this off as a window shows. Studio observes the key and turns it back on.
void window_set_clear_title_bar(Id self, Sel cmd, signed char clear) {
    const bool tell = host_displays() && (number_prop(self, "titlebarAppearsTransparent") != 0) != (clear != 0);
    const Id key = tell ? constant_string("titlebarAppearsTransparent") : nullptr;
    if (tell) msg<void>(self, "willChangeValueForKey:", key);
    set_b(self, cmd, clear);
    if (tell) msg<void>(self, "didChangeValueForKey:", key);
    update_title_bar(self);
    follow_own_title_bar(self);
}
void window_set_alpha(Id self, Sel cmd, double alpha) {
    if (!host_displays()) return set_d(self, cmd, alpha);
    alpha = std::clamp(alpha, 0.0, 1.0);
    if (std::exchange(slot_of(self, cmd).v[0], alpha) == alpha || S(self).backend_id == 0) return;
    if (const auto canvas = g_canvases.find(self); canvas != g_canvases.end()) update_shadow(self, canvas->second);
    appkit_backend().set_opacity(S(self).backend_id, alpha);
}

void update_size_limits(Id self) {
    const State& s = S(self);
    if (!host_displays() || s.backend_id == 0 || s.popup_of != nullptr) return;
    // Qt's "no maximum" is 2^24 - 1, and AppKit's the largest double.
    const auto limit = [](double size) { return size > 0 && size < 1e6 ? static_cast<int>(std::lround(size)) : 0; };
    const Slot least = slot(self, "contentMinSize"), most = slot(self, "contentMaxSize");
    appkit_backend().set_size_limits(s.backend_id,
                                     {limit(least.v[0]), limit(least.v[1]), limit(most.v[0]), limit(most.v[1])});
}
void window_set_size_limit(Id self, Sel cmd, Size size) {
    set_s(self, cmd, size);
    update_size_limits(self);
}

void layout_content(Id self) {
    const State& s = S(self);
    if (s.content_view == nullptr) return;
    const Size size = content_rect_for(s.frame, s.style_mask).size;
    // The game only: Studio rounds its own canvas to whole pixels.
    const double scale = host_displays() ? 1.0 : appkit_backend().window_scale(s.backend_id);
    // SDL rounds to the nearest pixel. Roblox truncates, so even a rounding error can shrink the drawable.
    const auto aligned = [scale](double points) {
        if (scale <= 1.0) return points;
        const double pixels = std::round(points * scale);
        const double extent = pixels / scale;
        return extent * scale < pixels ? std::nextafter(extent, pixels) : extent;
    };
    msg<void>(s.content_view, "setFrame:", rect_of(0, 0, aligned(size.width), aligned(size.height)));
    mark_dirty(self);
}

Id window_init(Id self, Sel cmd, Rect content, std::uint64_t mask, std::uint64_t backing, signed char defer);
Rect screen_frame(Id self, Sel);
// The rectangle counts from the screen's bottom left corner. The Player knows one screen.
Id window_init_screen(Id self, Sel cmd, Rect content, std::uint64_t mask, std::uint64_t backing, signed char defer,
                      Id screen) {
    if (host_displays() && screen != nullptr) {
        const Point corner = screen_frame(screen, nullptr).origin;
        content.origin.x += corner.x, content.origin.y += corner.y;
    }
    return window_init(self, cmd, content, mask, backing, defer);
}
Id window_init(Id self, Sel, Rect content, std::uint64_t mask, std::uint64_t, signed char) {
    State& s = S(self);
    s.style_mask = mask;
    s.frame = frame_rect_for(content, mask);
    appkit::WindowSpec spec = backend_spec(self);
    // A frameless window opened over Studio's may turn out to be a menu, which is placed when it shows.
    spec.scratch = host_displays() && spec.borderless && std::ranges::any_of(all_windows(), [](Id other) {
                       return S(other).visible && (S(other).style_mask & kStyleTitled) != 0;
                   });
    s.backend_id = appkit_backend().create_window(spec);
    if (spec.scratch) sync_backend(self);
    // The backend may size and place the window itself, as it does the game
    // window from config.yaml and its saved geometry.
    int x = 0, y = 0, width = 0, height = 0;
    appkit_backend().get_frame(s.backend_id, x, y, width, height);
    if (width > 0 && height > 0 && (width != spec.width || height != spec.height)) {
        s.frame = frame_rect_for(rect_of(x, screen_height() - (y + height), width, height), mask);
    }
    s.number = s.backend_id;
    set_number_prop(self, "opaque", 1);
    if (host_displays()) set_number_prop(self, "alphaValue", 1);
    windows_by_backend()[s.backend_id] = self;
    all_windows().push_back(self);
    return self;
}

Rect window_frame(Id self, Sel) { return S(self).frame; }

void window_set_frame_display(Id self, Sel, Rect frame, signed char) {
    S(self).frame = frame;
    sync_backend(self);
    layout_content(self);
}
void window_set_frame_animate(Id self, Sel, Rect frame, signed char display, signed char) {
    window_set_frame_display(self, nullptr, frame, display);
}
void window_set_origin(Id self, Sel, Point origin) {
    S(self).frame.origin = origin;
    sync_backend(self);
}
void window_set_content_size(Id self, Sel, Size size) {
    State& s = S(self);
    s.frame.size = frame_rect_for(rect_of(0, 0, size.width, size.height), s.style_mask).size;
    sync_backend(self);
    layout_content(self);
}
Rect window_content_for_frame(Id, Sel, Rect frame, std::uint64_t mask) { return content_rect_for(frame, mask); }
Rect window_frame_for_content(Id, Sel, Rect content, std::uint64_t mask) { return frame_rect_for(content, mask); }
// The one-argument forms use the window's own style mask.
Rect window_own_content_for_frame(Id self, Sel, Rect frame) { return content_rect_for(frame, S(self).style_mask); }
Rect window_own_frame_for_content(Id self, Sel, Rect content) { return frame_rect_for(content, S(self).style_mask); }
Rect window_class_content_for_frame(Class, Sel, Rect frame, std::uint64_t mask) {
    return content_rect_for(frame, mask);
}
Rect window_class_frame_for_content(Class, Sel, Rect content, std::uint64_t mask) {
    return frame_rect_for(content, mask);
}

Id window_content_view(Id self, Sel) { return S(self).content_view; }
void window_set_content_view(Id self, Sel, Id view) {
    State& s = S(self);
    if (view == s.content_view) return;
    if (view != nullptr) objc::retain(view);
    if (s.content_view != nullptr) {
        attach_window(s.content_view, nullptr);
        objc::release(s.content_view);
    }
    s.content_view = view;
    move_title_buttons(self);
    if (view == nullptr) return;
    if (S(view).superview != nullptr) view_detach(view);
    layout_content(self);
    attach_window(view, self);
    if (s.first_responder == nullptr) set_first_responder(self, self);
}

Id window_title(Id self, Sel) { return string_utf8(S(self).title); }
void window_set_title(Id self, Sel, Id title) {
    State& s = S(self);
    s.title = title != nullptr ? utf8_of(title) : "";
    appkit_backend().set_title(s.backend_id, s.title);
}

// NSWindowStyleMaskFullScreen. Qt reads it to know whether to enter or leave.
constexpr std::uint64_t kFullScreenStyle = 1U << 14;
std::uint64_t window_style(Id self, Sel) {
    const State& s = S(self);
    return s.fullscreen && host_displays() ? s.style_mask | kFullScreenStyle : s.style_mask;
}
void window_set_style(Id self, Sel, std::uint64_t mask) {
    S(self).style_mask = host_displays() ? mask & ~kFullScreenStyle : mask;
    sync_backend(self);
    layout_content(self);
    update_title_bar(self);
    follow_own_title_bar(self);
}

void window_set_key_state(Id self, bool key) {
    State& s = S(self);
    if (s.key == key) return;
    s.key = key;
    if (key) {
        g_key_window = self;
        if (s.popup_of == nullptr) g_main_window = self;
        post("NSWindowDidBecomeKeyNotification", self);
        if (s.first_responder != nullptr && responds(s.first_responder, "becomeFirstResponder"))
            msg<signed char>(s.first_responder, "becomeFirstResponder");
        if (s.popup_of == nullptr) tell_delegate(self, "windowDidBecomeMain:", nullptr);
    } else {
        if (g_key_window == self) g_key_window = nullptr;
        for (const Overlaid& o : g_overlays) {
            if (S(o.view).responder_of == self) o.overlay->keys_left();
        }
        post("NSWindowDidResignKeyNotification", self);
        if (s.popup_of == nullptr) tell_delegate(self, "windowDidResignMain:", nullptr);
    }
    text_input_focus_changed();
}

std::atomic<HostedWindowHandler> g_hosted_window{nullptr};

bool shown_elsewhere(Id self, bool shown) {
    const HostedWindowHandler handler = g_hosted_window.load();
    return handler != nullptr && handler(self, shown);
}

// ---- Popups: in Studio, menus, drop-downs and tooltips are attached to the window they open over, which keeps the
// keyboard. The window system fixes a popup's owner and place when it is made, so each show makes a new backend window.

void window_order_out(Id self, Sel, Id);
bool close_window(Id self);
bool rehost(Id self, Id owner);

bool touches(const Rect& a, const Rect& b) {
    constexpr double kGap = 8;
    return a.origin.x < b.origin.x + b.size.width + kGap && b.origin.x < a.origin.x + a.size.width + kGap &&
           a.origin.y < b.origin.y + b.size.height + kGap && b.origin.y < a.origin.y + a.size.height + kGap;
}

// Qt's tool windows without a system title bar: Studio's ribbon menus and floating dock panels. Unlike a menu, one is
// the key window while in use, and a ribbon menu closes when it stops being that. The window system still gives the
// keyboard to the window it opened over.
bool is_tool_panel(Id window) {
    const std::uint64_t mask = S(window).style_mask;
    return (mask & kStyleUtility) != 0 && title_bar_height(mask) == 0 && number_prop(window, "level") < kPopUpMenuLevel;
}

Id popup_root(Id window) {
    while (S(window).popup_of != nullptr) window = S(window).popup_of;
    return window;
}

// The old key window hears of it once the new one is in place, as Qt expects.
void move_key_to(Id window) {
    const Id before = g_key_window;
    if (before == window) return;
    if (responds(window, "canBecomeKeyWindow") && msg<signed char>(window, "canBecomeKeyWindow") == 0) return;
    g_key_window = window;
    if (before != nullptr) window_set_key_state(before, false);
    window_set_key_state(window, true);
}

// The menu a submenu opens beside, else the window in use; null for a window that isn't a popup.
Id popup_owner(Id self) {
    const State& s = S(self);
    const bool panel = is_tool_panel(self);
    if (!host_displays() ||
        (!panel && ((s.style_mask & kStyleTitled) != 0 || number_prop(self, "level") < kPopUpMenuLevel)))
        return nullptr;
    // A panel stays when another closes, so it never hangs from one.
    for (auto it = g_open_popups.rbegin(); !panel && it != g_open_popups.rend(); ++it) {
        if (*it == self || is_tooltip(*it) || (is_tool_panel(*it) && !S(*it).key)) continue;
        if (touches(S(*it).frame, s.frame)) return *it;
    }
    for (Id window : {s.parent_window, g_key_window, g_main_window}) {
        if (window != self && is_open(window) && S(window).popup_of == nullptr) return window;
    }
    return nullptr;
}

void tie_dialog(Id dialog, Id owner) {
    if (std::exchange(S(dialog).dialog_of, owner) == owner) return;
    appkit_backend().set_owner(S(dialog).backend_id, owner != nullptr ? S(owner).backend_id : 0);
}
// Hiding or closing a backend window does the same to the dialogs tied to it, which Qt would never hear of. They
// move to the window below it.
void untie_dialogs(Id window) {
    const Id below = is_open(S(window).dialog_of) ? S(window).dialog_of : nullptr;
    tie_dialog(window, nullptr);
    for (Id other : all_windows()) {
        if (S(other).dialog_of == window) tie_dialog(other, below);
    }
}

// Closing a backend window closes its popups with it.
void release_popups(Id owner) {
    for (Id window : std::vector<Id>(all_windows())) {
        if (!std::ranges::contains(all_windows(), window) || S(window).popup_of != owner) continue;
        if (S(window).visible) window_order_out(window, nullptr, nullptr);
        if (!rehost(window, nullptr)) close_window(window);
    }
}

// Moves a hidden window to a new backend window, a popup of `owner` or on its own. False keeps the old one.
bool rehost(Id self, Id owner) {
    State& s = S(self);
    const Id before = std::exchange(s.popup_of, owner);
    appkit::WindowSpec spec = backend_spec(self);
    spec.scratch = true;
    const int made = appkit_backend().create_window(spec);
    if (made == 0) {
        s.popup_of = before;
        return false;
    }
    release_popups(self);
    const int old = std::exchange(s.backend_id, made);
    s.number = made;
    windows_by_backend().erase(old);
    windows_by_backend()[made] = self;
    appkit_backend().destroy_window(old);
    mtl::forget_layers(old);
    redraw_from_scratch(self);
    s.shadow = false;
    update_title_bar(self);
    if (const double alpha = number_prop(self, "alphaValue"); alpha != 1) appkit_backend().set_opacity(made, alpha);
    update_size_limits(self);
    return true;
}

bool prepare_popup(Id self) {
    const State& s = S(self);
    if (!s.visible && s.backend_id != 0) {
        const Id owner = popup_owner(self);
        if (owner != nullptr || s.popup_of != nullptr) rehost(self, owner);
    }
    return s.popup_of != nullptr;
}

void tell_moved(Id window) {
    post("NSWindowDidMoveNotification", window);
    tell_delegate(window, "windowDidMove:", nullptr);
}

void dismiss_popup(Id popup) {
    objc::retain(popup);
    const Id delegate = S(popup).delegate;
    const bool closes = delegate == nullptr || !responds(delegate, "windowShouldClose:") ||
                        msg<signed char>(delegate, "windowShouldClose:", popup) != 0;
    if (closes && std::ranges::contains(g_open_popups, popup)) window_order_out(popup, nullptr, nullptr);
    objc::release(popup);
}

void dismiss_popups_over(Id window) {
    const std::vector<Id> open = g_open_popups;
    for (auto it = open.rbegin(); it != open.rend(); ++it) {
        if (!std::ranges::contains(g_open_popups, *it)) continue;
        if (popup_root(*it) != window) continue;
        if (is_tool_panel(*it)) {
            window_set_key_state(*it, false);
        } else {
            dismiss_popup(*it);
        }
    }
}

void window_order_front(Id self, Sel, Id) {
    const bool popup = prepare_popup(self);
    const bool opens = !S(self).visible;
    S(self).visible = true;
    if (opens) {
        show_all(self);
    } else {
        mark_dirty(self);
    }
    appkit_backend().show(S(self).backend_id, !shown_elsewhere(self, true));
    if (!popup || !opens) return;
    g_open_popups.push_back(self);
    if (!is_tool_panel(self) && !passes_clicks(self)) note_menu_opened(popup_root(self));
    // The window system reports no move for a popup that opens where it was asked to, and Qt 5 ignores input to a
    // window until it hears of one.
    tell_moved(self);
}
void window_make_key_and_order_front(Id self, Sel, Id) {
    if (prepare_popup(self)) {
        window_order_front(self, nullptr, nullptr);
        if (is_tool_panel(self) && g_key_window != nullptr) move_key_to(self);
        return;
    }
    State& s = S(self);
    s.visible = true;
    const bool here = !shown_elsewhere(self, true);
    appkit_backend().show(s.backend_id, here);
    if (here) appkit_backend().raise(s.backend_id);
    window_set_key_state(self, true);
    show_all(self);
}
void window_order_out(Id self, Sel, Id) {
    State& s = S(self);
    s.visible = false;
    std::erase(g_open_popups, self);
    untie_dialogs(self);
    shown_elsewhere(self, false);
    appkit_backend().show(s.backend_id, false);
    if (s.key && s.popup_of != nullptr && is_open(popup_root(self))) move_key_to(popup_root(self));
    window_set_key_state(self, false);
}
// The child stays its own backend window; a page shown for it sits on the parent (parent_surface).
void window_add_child(Id self, Sel, Id child, std::int64_t) {
    if (child != nullptr && child != self) S(child).parent_window = self;
}
void window_remove_child(Id self, Sel, Id child) {
    if (child != nullptr && S(child).parent_window == self) S(child).parent_window = nullptr;
}
constexpr std::int64_t kSheetStop = -1000;
// Parent and sheet are retained while the sheet is open.
struct Sheet {
    Id parent;
    const void* handler;
};
void release_sheet(Id sheet, const Sheet& entry) {
    if (entry.handler != nullptr) block_release(entry.handler);
    objc::release(entry.parent);
    objc::release(sheet);
}
std::map<Id, Sheet>& sheets() {
    static auto* open = new std::map<Id, Sheet>;
    return *open;
}
Id window_attached_sheet(Id self, Sel) { return object_prop(self, "attachedSheet"); }
signed char window_is_sheet(Id self, Sel) { return sheets().contains(self) ? 1 : 0; }
void window_begin_sheet(Id self, Sel, Id sheet, const void* handler) {
    if (sheet == nullptr) return;
    const Sheet entry{objc::retain(self), handler != nullptr ? block_copy(handler) : nullptr};
    objc::retain(sheet);
    if (const auto it = sheets().find(sheet); it != sheets().end()) {
        const Sheet old = it->second;
        sheets().erase(it);
        if (old.parent != self) set_object_prop(old.parent, "attachedSheet", nullptr);
        release_sheet(sheet, old);
    }
    sheets()[sheet] = entry;
    set_object_prop(self, "attachedSheet", sheet);
    open_dialog_over(sheet, self);
    msg<void>(sheet, "makeKeyAndOrderFront:", nullptr);
}

constexpr std::array<const char*, 4> kBorderKeys = {
    "contentBorder0", "contentBorder1", "contentBorder2", "contentBorder3"};
double window_content_border(Id self, Sel, std::uint64_t edge) {
    return edge < kBorderKeys.size() ? number_prop(self, kBorderKeys[edge]) : 0.0;
}
void window_set_content_border(Id self, Sel, double thickness, std::uint64_t edge) {
    if (edge < kBorderKeys.size()) set_number_prop(self, kBorderKeys[edge], thickness);
}
void window_set_border_recalculates(Id, Sel, signed char, std::uint64_t) {}
constexpr std::uint64_t kOcclusionVisible = 1U << 1;
std::uint64_t window_occlusion(Id self, Sel) { return S(self).visible ? kOcclusionVisible : 0; }

constexpr std::int64_t kDepthTwentyFourBitRgb = 0x208;
std::int64_t window_depth_limit(Id self, Sel) {
    const double depth = number_prop(self, "depthLimit");
    return depth != 0 ? static_cast<std::int64_t>(depth) : kDepthTwentyFourBitRgb;
}
void window_set_depth_limit(Id self, Sel, std::int64_t depth) {
    set_number_prop(self, "depthLimit", static_cast<double>(depth));
}
void window_set_title_with_file(Id self, Sel, Id path) {
    set_object_prop(self, "representedFilename", path);
    const std::string text = path != nullptr ? utf8_of(path) : "";
    msg<void>(self, "setTitle:", string_utf8(text.substr(text.find_last_of('/') + 1).c_str()));
}
void window_end_sheet(Id, Sel, Id sheet, std::int64_t code) {
    const auto it = sheets().find(sheet);
    if (it == sheets().end()) return;
    const Sheet ended = it->second;
    sheets().erase(it);
    set_object_prop(ended.parent, "attachedSheet", nullptr);
    msg<void>(sheet, "orderOut:", nullptr);
    if (ended.handler != nullptr) call_block<void>(ended.handler, code);
    release_sheet(sheet, ended);
}
void window_end_sheet_stop(Id self, Sel, Id sheet) { window_end_sheet(self, nullptr, sheet, kSheetStop); }

}  // namespace

void open_dialog_over(Id dialog, Id owner) {
    if (!host_displays() || !std::ranges::contains(all_windows(), dialog) || S(dialog).popup_of != nullptr) return;
    for (Id window : {owner, g_key_window, g_main_window}) {
        if (!is_open(window)) continue;
        window = popup_root(window);
        // A window can't stay above one that stays above it.
        Id above = window;
        while (above != nullptr && above != dialog) above = S(above).dialog_of;
        if (above == dialog || !is_open(window)) continue;
        tie_dialog(dialog, window);
        return;
    }
}

void set_hosted_window_handler(HostedWindowHandler handler) { g_hosted_window.store(handler); }

std::optional<ParentSurface> parent_surface(Id window) {
    const Id parent = window != nullptr ? S(window).parent_window : nullptr;
    if (parent == nullptr || !std::ranges::contains(open_windows(), parent)) return std::nullopt;
    const int backend = S(parent).backend_id;
    ParentSurface surface{.handle = appkit_backend().export_handle(backend)};
    if (surface.handle.empty()) return std::nullopt;
    int x = 0, y = 0;
    appkit_backend().get_frame(backend, x, y, surface.width, surface.height);
    return surface;
}

namespace {
void window_make_key(Id self, Sel) {
    // Studio does this to a dock panel before it shows, when the panel has yet to be attached to the main window.
    if (host_displays() && !S(self).visible && is_tool_panel(self)) return;
    if (S(self).popup_of == nullptr) {
        window_set_key_state(self, true);
    } else if (is_tool_panel(self)) {
        move_key_to(self);
    }
}
signed char window_is_key(Id self, Sel) { return S(self).key; }
signed char window_is_main(Id self, Sel) { return g_main_window == self; }
signed char window_is_visible(Id self, Sel) { return S(self).visible && !S(self).miniaturized; }

bool close_window(Id self) {
    State& s = S(self);
    if (s.backend_id == 0) return false;
    tell_delegate(self, "windowWillClose:", nullptr);
    post("NSWindowWillCloseNotification", self);
    window_order_out(self, nullptr, nullptr);
    release_popups(self);
    appkit_backend().destroy_window(s.backend_id);
    windows_by_backend().erase(s.backend_id);
    g_canvases.erase(self);
    g_dirty_windows.erase(self);
    auto& list = all_windows();
    list.erase(std::remove(list.begin(), list.end(), self), list.end());
    s.backend_id = 0;
    s.popup_of = nullptr;
    if (host_displays() && g_main_window == self) g_main_window = nullptr;
    return true;
}
void window_close(Id self, Sel) {
    if (close_window(self)) note_window_closed();
}
void window_perform_close(Id self, Sel, Id) {
    Id delegate = S(self).delegate;
    if (delegate != nullptr && responds(delegate, "windowShouldClose:") &&
        msg<signed char>(delegate, "windowShouldClose:", self) == 0)
        return;
    window_close(self, nullptr);
}
void window_miniaturize(Id self, Sel, Id) {
    // A tiling desktop may have no way to minimize. The window system says so when it did.
    if (S(self).own_title_bar) return appkit_backend().minimize(S(self).backend_id);
    S(self).miniaturized = true;
    appkit_backend().minimize(S(self).backend_id);
    post("NSWindowDidMiniaturizeNotification", self);
}
void window_deminiaturize(Id self, Sel, Id) {
    S(self).miniaturized = false;
    appkit_backend().restore(S(self).backend_id);
    post("NSWindowDidDeminiaturizeNotification", self);
}
signed char window_is_miniaturized(Id self, Sel) { return S(self).miniaturized; }
// In Studio the window system may have restored it since: its state, not ours, says which way to go. The Player
// keeps the flag: when zoomed it sets its frame to the screen's, which a maximized window can't take.
signed char window_is_zoomed(Id self, Sel) {
    const State& s = S(self);
    return s.backend_id != 0 && host_displays() ? appkit_backend().maximized(s.backend_id) : s.zoomed;
}
// A window that covers its display would go back to that size when restored, which looks like nothing happened.
std::optional<Rect> smaller_if_covering(const Rect& frame) {
    constexpr double kCovers = 0.9, kKeep = 0.75;
    const double left = frame.origin.x, top = screen_height() - (frame.origin.y + frame.size.height);
    const double x = left + frame.size.width / 2, y = top + frame.size.height / 2;
    const auto displays = screen_displays();
    const auto on = std::ranges::find_if(displays, [&](const appkit::Display& d) {
        return x >= d.x && x < d.x + d.width && y >= d.y && y < d.y + d.height;
    });
    if (on == displays.end() || frame.size.width < on->width * kCovers || frame.size.height < on->height * kCovers)
        return std::nullopt;
    const double width = std::round(on->width * kKeep), height = std::round(on->height * kKeep);
    return rect_of(std::round(x - width / 2), std::round(screen_height() - y - height / 2), width, height);
}
void window_zoom(Id self, Sel, Id) {
    State& s = S(self);
    s.zoomed = window_is_zoomed(self, nullptr) == 0;
    if (s.backend_id == 0 || !host_displays()) return;
    if (s.zoomed) {
        if (const std::optional<Rect> smaller = smaller_if_covering(s.frame))
            window_set_frame_display(self, nullptr, *smaller, 1);
    }
    appkit_backend().set_maximized(s.backend_id, s.zoomed);
}
void window_toggle_fullscreen(Id self, Sel, Id) {
    State& s = S(self);
    s.fullscreen = !s.fullscreen;
    post(s.fullscreen ? "NSWindowWillEnterFullScreenNotification" : "NSWindowWillExitFullScreenNotification", self);
    tell_delegate(self, s.fullscreen ? "windowWillEnterFullScreen:" : "windowWillExitFullScreen:", nullptr);
    appkit_backend().set_fullscreen(s.backend_id, s.fullscreen);
}

Id window_first_responder(Id self, Sel) { return S(self).first_responder; }
signed char window_make_first_responder(Id self, Sel, Id responder) {
    State& s = S(self);
    if (responder == s.first_responder) return 1;
    if (responder != nullptr && responder != self && msg<signed char>(responder, "acceptsFirstResponder") == 0)
        return 0;
    if (s.first_responder != nullptr && msg<signed char>(s.first_responder, "resignFirstResponder") == 0) return 0;
    set_first_responder(self, responder);
    if (responder != nullptr) msg<signed char>(responder, "becomeFirstResponder");
    text_input_focus_changed();
    return 1;
}

std::int64_t window_number(Id self, Sel) { return S(self).number; }
double window_scale(Id self, Sel) { return appkit_backend().window_scale(S(self).backend_id); }
Id window_delegate(Id self, Sel) { return S(self).delegate; }
void window_set_delegate(Id self, Sel, Id delegate) { S(self).delegate = delegate; }
Id screen_make(std::size_t index);
Id window_screen(Id self, Sel) {
    const int id = S(self).backend_id;
    return screen_make(host_displays() && id != 0 ? appkit_backend().window_display(id) : 0);
}
Point window_point_to_screen(Id self, Sel, Point p) { return window_to_screen(self, p); }
Point window_point_from_screen(Id self, Sel, Point p) {
    const Rect& f = S(self).frame;
    return Point{p.x - f.origin.x, p.y - f.origin.y};
}
Rect window_rect_to_screen(Id self, Sel, Rect r) {
    r.origin = window_to_screen(self, r.origin);
    return r;
}
Rect window_rect_from_screen(Id self, Sel, Rect r) {
    r.origin = window_point_from_screen(self, nullptr, r.origin);
    return r;
}
Id window_standard_button(Id self, Sel, std::int64_t which) { return title_button(self, which); }
std::int64_t window_at_point(Class, Sel, Point p, std::int64_t) {
    for (auto it = g_open_popups.rbegin(); it != g_open_popups.rend(); ++it) {
        if (!passes_clicks(*it) && contains(S(*it).frame, p)) return S(*it).number;
    }
    for (auto it = all_windows().rbegin(); it != all_windows().rend(); ++it) {
        if (S(*it).visible && !passes_clicks(*it) && contains(S(*it).frame, p)) return S(*it).number;
    }
    return 0;
}
// The client may keep the views; overlays and layers look up their window on every pump.
void forget_window(Id view) {
    S(view).window = nullptr;
    views_changed();
    for (Id sub : S(view).subviews) forget_window(sub);
}
void window_dealloc(Id self, Sel) {
    remove_title_buttons(self);
    close_window(self);
    set_first_responder(self, nullptr);
    if (Id content = S(self).content_view) forget_window(content);
    ak_dealloc(self, nullptr);
}

Id screen_make(std::size_t index) {
    static std::map<std::size_t, Id> cache;
    Id& screen = cache[index];
    if (screen == nullptr) {
        screen = make_instance(objc::class_named("NSScreen"));
        set_number_prop(screen, "index", static_cast<double>(index));
    }
    return screen;
}
appkit::Display display_of(Id self) {
    const auto displays = screen_displays();
    const auto index = static_cast<std::size_t>(number_prop(self, "index"));
    return index < displays.size() ? displays[index] : appkit::Display{0, 0, 1920, 1080, 1, 60, ""};
}
Id screen_main(Class, Sel) { return screen_make(0); }
Id view_display_link(Id self, Sel, Id target, Sel selector) { return display_link_create(target, selector, self); }
Id screen_all(Class, Sel) {
    std::vector<Id> list;
    const std::size_t count = screen_displays().size();
    for (std::size_t i = 0; i < count; ++i) list.push_back(screen_make(i));
    return array_from(list);
}
Rect screen_frame(Id self, Sel) {
    const appkit::Display d = display_of(self);
    return rect_of(d.x, screen_height() - (d.y + d.height), d.width, d.height);
}
double screen_scale(Id self, Sel) { return display_of(self).scale; }
// NSWindowDepthTwentyfourBitRGB.
std::int32_t screen_depth(Id, Sel) { return 0x208; }
Id screen_name(Id self, Sel) { return string_utf8(display_of(self).name); }
std::int64_t screen_max_fps(Id self, Sel) {
    return graphics::ScreenFramesPerSecond(graphics::CurrentPresentModePolicy(), display_of(self).refresh_hz);
}
double screen_refresh_interval(Id self, Sel) { return 1.0 / display_of(self).refresh_hz; }
Id screen_device_description(Id self, Sel) {
    return dictionary_from(
        {{constant_string("NSScreenNumber"),
          number_integer(static_cast<std::int64_t>(number_prop(self, "index")) + 1)}});
}
Insets screen_safe_area(Id, Sel) { return Insets{}; }

}  // namespace

Id window_under(Id window, Point at) {
    const Id root = popup_root(window);
    for (auto it = g_open_popups.rbegin(); it != g_open_popups.rend(); ++it) {
        if (popup_root(*it) == root && !passes_clicks(*it) && contains(S(*it).frame, at)) return *it;
    }
    return is_open(root) && contains(S(root).frame, at) ? root : nullptr;
}

double view_refresh_hz(Id view) {
    Id window = view != nullptr ? msg<Id>(view, "window") : nullptr;
    Id screen = window != nullptr ? msg<Id>(window, "screen") : nullptr;
    return display_of(screen != nullptr ? screen : screen_make(0)).refresh_hz;
}

// Puts the content's top-left at backend point (x, y).
void place_content_at(State& s, double x, double y) {
    const Point origin = backend_origin(s);
    s.frame.origin =
        Point{x + origin.x, screen_height() - (y + origin.y) - s.frame.size.height + title_bar_height(s.style_mask)};
}

// SDL can move a window without a move event: on Wayland, fullscreen puts it at 0,0 and leaving puts it back.
void follow_backend_position(State& s) {
    int x = 0, y = 0, width = 0, height = 0;
    appkit_backend().get_frame(s.backend_id, x, y, width, height);
    if (width > 0 && height > 0) place_content_at(s, x, y);
}

// Qt sets the style again as it hears of the change, which sends the backend the size known here.
void tell_full_screen(Id window, const char* notification) {
    if (!host_displays()) return;
    int x = 0, y = 0, width = 0, height = 0;
    appkit_backend().get_frame(S(window).backend_id, x, y, width, height);
    if (width > 0 && height > 0) {
        appkit::RawEvent resize;
        resize.kind = appkit::EventKind::kWindowResized;
        resize.window = S(window).backend_id;
        resize.dx = width;
        resize.dy = height;
        window_deliver(window, resize);
    }
    post(notification, window);
}

void tell_backing_changed(Id view) {
    if (responds(view, "viewDidChangeBackingProperties")) msg<void>(view, "viewDidChangeBackingProperties");
    for (Id sub : std::vector<Id>(S(view).subviews)) tell_backing_changed(sub);
}

void follow_screen(Id window) {
    State& s = S(window);
    const double scale = appkit_backend().window_scale(s.backend_id);
    const std::size_t display = appkit_backend().window_display(s.backend_id);
    const bool moved = std::exchange(s.told_display, display) != display;
    const bool scaled = std::exchange(s.told_scale, scale) != scale;
    if (!moved && !scaled) return;
    static std::vector<appkit::Display> told;
    if (std::vector<appkit::Display> now = screen_displays(true); now != told) {
        told = std::move(now);
        post("NSApplicationDidChangeScreenParametersNotification",
             cmsg(objc::class_named("NSApplication"), "sharedApplication"));
    }
    if (moved) {
        post("NSWindowDidChangeScreenNotification", window);
        tell_delegate(window, "windowDidChangeScreen:", nullptr);
    }
    if (!scaled) return;
    post("NSWindowDidChangeBackingPropertiesNotification", window);
    tell_delegate(window, "windowDidChangeBackingProperties:", nullptr);
    if (s.content_view != nullptr) tell_backing_changed(s.content_view);
    redraw_from_scratch(window);
    if (moved) return;
    // Qt paints all of a window again on a new screen or size, but not at a new scale.
    const Rect content = content_rect_for(s.frame, s.style_mask);
    for (const double shorter : {1.0, 0.0}) {
        appkit::RawEvent resize;
        resize.kind = appkit::EventKind::kWindowResized;
        resize.window = s.backend_id;
        resize.dx = content.size.width;
        resize.dy = content.size.height - shorter;
        window_deliver(window, resize);
    }
}

void refit_open_windows(int shorter) {
    for (Id window : std::vector<Id>(all_windows())) {
        const State& s = S(window);
        if (!s.visible) continue;
        int x = 0, y = 0, width = 0, height = 0;
        appkit_backend().get_frame(s.backend_id, x, y, width, height);
        if (width <= 0 || height <= shorter) continue;
        appkit::RawEvent resize;
        resize.kind = appkit::EventKind::kWindowResized;
        resize.window = s.backend_id;
        resize.dx = width;
        resize.dy = height - shorter;
        window_deliver(window, resize);
    }
}

bool is_open(Id window) {
    return window != nullptr && std::ranges::contains(all_windows(), window) && S(window).visible;
}

bool menu_is_open_over(Id window) {
    return std::ranges::any_of(g_open_popups, [&](Id popup) {
        return !is_tool_panel(popup) && !passes_clicks(popup) && popup_root(popup) == window;
    });
}

bool has_edges(Id window) {
    constexpr std::uint64_t kResizable = 1U << 3;
    if (!is_open(window) || (S(window).style_mask & kResizable) == 0) return false;
    if (S(window).own_title_bar) return !S(window).fullscreen && window_is_zoomed(window, nullptr) == 0;
    return S(window).popup_of != nullptr && is_floating_dock(S(window));
}

std::uint32_t title_bar_color(Id window) {
    return solid_color(object_prop(window, "backgroundColor")).value_or(0) & 0xffffff;
}

void set_dragged_frame(Id window, Rect frame) {
    window_set_frame_display(window, nullptr, frame, 1);
    tell_moved(window);
}

bool move_popup(Id window, Point origin) {
    if (!is_open(window) || S(window).popup_of == nullptr) return false;
    window_set_origin(window, nullptr, origin);
    tell_moved(window);
    return true;
}

Id key_holder(Id window) {
    const Id key = g_key_window;
    return key != nullptr && window != nullptr && popup_root(key) == window ? key : window;
}

void follow_click(Id window) {
    if (window == nullptr) return;
    const bool popup = S(window).popup_of != nullptr;
    if (popup ? is_tool_panel(window) : key_holder(window) != window) move_key_to(window);
}

void window_deliver(Id window, const appkit::RawEvent& event) {
    using appkit::EventKind;
    State& s = S(window);
    switch (event.kind) {
    case EventKind::kWindowResized: {
        // Qt takes the size a window has when it hears of a maximize as the one to restore, so it hears of that first.
        if (const bool zoomed = host_displays() && window_is_zoomed(window, nullptr) != 0;
            std::exchange(s.told_zoomed, zoomed) != zoomed) {
            post("NSWindowDidResizeNotification", window);
            tell_delegate(window, "windowDidResize:", nullptr);
        }
        const double h = event.dy + title_bar_height(s.style_mask);
        s.frame.origin.y += s.frame.size.height - h;
        s.frame.size = Size{event.dx, h};
        follow_backend_position(s);
        layout_content(window);
        post("NSWindowDidResizeNotification", window);
        tell_delegate(window, "windowDidResize:", nullptr);
        break;
    }
    case EventKind::kWindowScreen: follow_screen(window); break;
    case EventKind::kWindowScale: {
        const double scale = appkit_backend().window_scale(s.backend_id);
        layout_content(window);
        if (std::exchange(s.told_scale, scale) == scale) break;
        post("NSWindowDidChangeBackingPropertiesNotification", window);
        tell_delegate(window, "windowDidChangeBackingProperties:", nullptr);
        if (s.content_view != nullptr) tell_backing_changed(s.content_view);
        break;
    }
    case EventKind::kWindowMoved:
        place_content_at(s, event.x, event.y);
        // Qt 5 ignores input to a window until it hears this after show.
        tell_moved(window);
        break;
    case EventKind::kWindowFocus:
        if (key_holder(window) == window) window_set_key_state(window, true);
        note_focus_changed();
        break;
    case EventKind::kWindowBlur:
        window_set_key_state(window, false);
        note_focus_changed();
        dismiss_popups_over(window);
        break;
    case EventKind::kWindowClose:
        if (s.popup_of != nullptr) {
            dismiss_popup(window);
        } else if (!host_displays() || !blocked_by_modal(window)) {
            // Qt drops the close of a window a dialog blocks but still answers that it may close.
            window_perform_close(window, nullptr, nullptr);
        }
        break;
    case EventKind::kWindowMinimized:
        s.miniaturized = true;
        post("NSWindowDidMiniaturizeNotification", window);
        break;
    case EventKind::kWindowRestored:
        s.miniaturized = false;
        post("NSWindowDidDeminiaturizeNotification", window);
        break;
    case EventKind::kWindowFullscreen:
        s.fullscreen = true;
        follow_backend_position(s);
        tell_full_screen(window, "NSWindowDidEnterFullScreenNotification");
        tell_delegate(window, "windowDidEnterFullScreen:", nullptr);
        break;
    case EventKind::kWindowWindowed:
        s.fullscreen = false;
        follow_backend_position(s);
        tell_full_screen(window, "NSWindowDidExitFullScreenNotification");
        tell_delegate(window, "windowDidExitFullScreen:", nullptr);
        break;
    default: break;
    }
}

void define_core() {
    Class root = &objc::g_nsobject_class;
    Builder responder("NSResponder", root);
    responder.ivar("_impl").method("dealloc", ak_dealloc);
    add_fallback(responder);
    responder.method("nextResponder", responder_next)
        .method("setNextResponder:", responder_set_next)
        .method("tryToPerform:with:", responder_try_to_perform)
        .method("interpretKeyEvents:", responder_interpret)
        .method("acceptsFirstResponder", responder_no)
        .method("becomeFirstResponder", responder_yes)
        .method("resignFirstResponder", responder_yes);
    define_props(responder, {{"menu", '@'}});
    for (const char* name :
         {"mouseDown:",
          "mouseUp:",
          "mouseMoved:",
          "mouseDragged:",
          "mouseEntered:",
          "mouseExited:",
          "rightMouseDown:",
          "rightMouseUp:",
          "rightMouseDragged:",
          "otherMouseDown:",
          "otherMouseUp:",
          "otherMouseDragged:",
          "scrollWheel:",
          "keyDown:",
          "keyUp:",
          "flagsChanged:",
          "magnifyWithEvent:",
          "cursorUpdate:",
          "touchesBeganWithEvent:",
          "touchesMovedWithEvent:",
          "touchesEndedWithEvent:",
          "touchesCancelledWithEvent:"}) {
        responder.method(name, forward_event);
    }
    Class responder_class = responder.finish();

    define_drag_info();
    Builder view("NSView", responder_class);
    add_drag_methods(view);
    view.method("init", initialized)
        .method("initWithFrame:", view_init_frame)
        .method("frame", view_frame)
        .method("setFrame:", view_set_frame)
        .method("bounds", view_bounds)
        .method("setBounds:", view_set_bounds)
        .method("setFrameOrigin:", view_set_origin)
        .method("setFrameSize:", view_set_size)
        .method("superview", view_superview)
        .method("window", view_window)
        .method("subviews", view_subviews)
        .method("addSubview:", view_add_subview)
        .method("addSubview:positioned:relativeTo:", view_add_subview_positioned)
        .method("removeFromSuperview", view_remove)
        .method("removeFromSuperviewWithoutNeedingDisplay", view_remove)
        .method("convertPoint:fromView:", view_convert_point_from)
        .method("convertPoint:toView:", view_convert_point_to)
        .method("convertRect:fromView:", view_convert_rect_from)
        .method("convertRect:toView:", view_convert_rect_to)
        .method("convertRectToBacking:", view_rect_to_backing)
        .method("convertSizeToBacking:", view_size_to_backing)
        .method("isFlipped", responder_no)
        .method("animator", view_animator)
        .method("setNeedsDisplay:", view_set_needs_display)
        .method("setNeedsDisplayInRect:", view_set_needs_display_in)
        .method("display", view_display)
        .method("lockFocus", view_lock_focus)
        .method("drawRect:", ignore_object)
        .method("viewDidMoveToWindow", ignore)
        .method("updateTrackingAreas", ignore)
        .method("discardCursorRects", view_discard_cursor_rects)
        .method("addCursorRect:cursor:", view_add_cursor_rect)
        .method("addTrackingArea:", view_add_tracking_area)
        .method("removeTrackingArea:", view_remove_tracking_area)
        .method("trackingAreas", view_tracking_areas)
        .method("hitTest:", view_hit_test_message)
        .method("setHidden:", view_set_hidden)  // Ahead of define_props, whose plain setter then gives way.
        .method("isHiddenOrHasHiddenAncestor", view_hidden_or_ancestor)
        .method("lockFocusIfCanDraw", view_lock_focus_if_can_draw)
        .method("unlockFocus", view_unlock_focus)
        .method("visibleRect", view_visible_rect)
        .method("getRectsBeingDrawn:count:", view_rects_being_drawn)
        .cmethod("focusView", view_focus_view)
        .method("inLiveResize", responder_no)
        .method("registerForDraggedTypes:", view_register_dragged)
        .method("registeredDraggedTypes", view_registered_dragged)
        .method("unregisterDraggedTypes", view_unregister_dragged)
        .method("dealloc", view_dealloc)
        .method("setLayer:", view_set_layer)
        .method("displayLinkWithTarget:selector:", view_display_link);
    define_props(view, {{"hidden", 'b', "isHidden"},
                        {"wantsLayer", 'b'},
                        {"clipsToBounds", 'b'},
                        {"layer", '@'},
                        {"autoresizingMask", 'i'},
                        {"autoresizesSubviews", 'b'},
                        {"alphaValue", 'd'},
                        {"translatesAutoresizingMaskIntoConstraints", 'b'},
                        {"postsBoundsChangedNotifications", 'b'},
                        {"layerContentsRedrawPolicy", 'i'},
                        {"layerContentsPlacement", 'i'},
                        {"canDrawSubviewsIntoLayer", 'b'},
                        {"allowedTouchTypes", 'i'},
                        {"focusRingType", 'i'},
                        {"postsFrameChangedNotifications", 'b'}});
    view.finish();

    Builder window("NSWindow", responder_class);
    add_drag_methods(window);
    window.method("initWithContentRect:styleMask:backing:defer:", window_init)
        .method("initWithContentRect:styleMask:backing:defer:screen:", window_init_screen)
        .method("cursorUpdate:", window_cursor_update)
        .method("frame", window_frame)
        .method("setFrame:display:", window_set_frame_display)
        .method("setFrame:display:animate:", window_set_frame_animate)
        .method("setFrameOrigin:", window_set_origin)
        .method("setContentSize:", window_set_content_size)
        .method("contentRectForFrameRect:", window_own_content_for_frame)
        .method("frameRectForContentRect:", window_own_frame_for_content)
        .method("contentRectForFrameRect:styleMask:", window_content_for_frame)
        .method("frameRectForContentRect:styleMask:", window_frame_for_content)
        .cmethod("contentRectForFrameRect:styleMask:", window_class_content_for_frame)
        .cmethod("frameRectForContentRect:styleMask:", window_class_frame_for_content)
        .method("contentView", window_content_view)
        .method("setContentView:", window_set_content_view)
        .method("title", window_title)
        .method("setTitle:", window_set_title)
        .method("styleMask", window_style)
        .method("setStyleMask:", window_set_style)
        .method("invalidateCursorRectsForView:", window_invalidate_cursor_rects)
        .method("makeKeyAndOrderFront:", window_make_key_and_order_front)
        .method("orderFront:", window_order_front)
        .method("orderOut:", window_order_out)
        .method("addChildWindow:ordered:", window_add_child)
        .method("removeChildWindow:", window_remove_child)
        .method("attachedSheet", window_attached_sheet)
        .method("endSheet:returnCode:", window_end_sheet)
        .method("endSheet:", window_end_sheet_stop)
        .method("beginSheet:completionHandler:", window_begin_sheet)
        .method("beginCriticalSheet:completionHandler:", window_begin_sheet)
        .method("contentBorderThicknessForEdge:", window_content_border)
        .method("setContentBorderThickness:forEdge:", window_set_content_border)
        .method("setAutorecalculatesContentBorderThickness:forEdge:", window_set_border_recalculates)
        .method("occlusionState", window_occlusion)
        .method("orderBack:", window_order_front)
        .method("flushWindow", window_flush)
        .method("colorSpace", window_color_space)
        .method("invalidateShadow", ignore)
        .method("makeKeyWindow", window_make_key)
        .method("makeMainWindow", window_make_key)
        .method("isKeyWindow", window_is_key)
        .method("isMainWindow", window_is_main)
        .method("isVisible", window_is_visible)
        .method("close", window_close)
        .method("performClose:", window_perform_close)
        .method("miniaturize:", window_miniaturize)
        .method("deminiaturize:", window_deminiaturize)
        .method("isMiniaturized", window_is_miniaturized)
        .method("zoom:", window_zoom)
        .method("isZoomed", window_is_zoomed)
        .method("toggleFullScreen:", window_toggle_fullscreen)
        .method("firstResponder", window_first_responder)
        .method("makeFirstResponder:", window_make_first_responder)
        .method("windowNumber", window_number)
        .method("backingScaleFactor", window_scale)
        .method("delegate", window_delegate)
        .method("setDelegate:", window_set_delegate)
        .method("screen", window_screen)
        .method("convertPointToScreen:", window_point_to_screen)
        .method("convertPointFromScreen:", window_point_from_screen)
        .method("convertRectToScreen:", window_rect_to_screen)
        .method("convertRectFromScreen:", window_rect_from_screen)
        .method("standardWindowButton:", window_standard_button)
        .method("performWindowDragWithEvent:", start_window_drag)
        .method("depthLimit", window_depth_limit)
        .method("setDepthLimit:", window_set_depth_limit)
        .method("setTitleWithRepresentedFilename:", window_set_title_with_file)
        .method("isSheet", window_is_sheet)
        .method("acceptsFirstResponder", responder_yes)
        .cmethod("windowNumberAtPoint:belowWindowWithWindowNumber:", window_at_point)
        .method("dealloc", window_dealloc)
        // Ahead of define_props, whose plain setters then give way.
        .method("setBackgroundColor:", window_set_background)
        .method("setTitlebarAppearsTransparent:", window_set_clear_title_bar)
        .method("setContentMinSize:", window_set_size_limit)
        .method("setContentMaxSize:", window_set_size_limit)
        .method("setAlphaValue:", window_set_alpha);
    define_props(window, {{"level", 'i'},
                          {"acceptsMouseMovedEvents", 'b'},
                          {"backgroundColor", '@'},
                          {"opaque", 'b', "isOpaque"},
                          {"hasShadow", 'b'},
                          {"movable", 'b', "isMovable"},
                          {"titleVisibility", 'i'},
                          {"titlebarAppearsTransparent", 'b'},
                          {"alphaValue", 'd'},
                          {"collectionBehavior", 'i'},
                          {"releasedWhenClosed", 'b', "isReleasedWhenClosed"},
                          {"restorable", 'b', "isRestorable"},
                          {"minSize", 's'},
                          {"maxSize", 's'},
                          {"contentMinSize", 's'},
                          {"contentMaxSize", 's'},
                          {"ignoresMouseEvents", 'b'},
                          {"hidesOnDeactivate", 'b'},
                          {"appearance", '@'},
                          {"dynamicDepthLimit", 'b', "hasDynamicDepthLimit"},
                          {"documentEdited", 'b', "isDocumentEdited"},
                          {"resizeIncrements", 's'},
                          {"tabbingMode", 'i'},
                          {"toolbar", '@'},
                          {"animationBehavior", 'i'},
                          {"representedFilename", '@'},
                          {"worksWhenModal", 'b'},
                          {"showsToolbarButton", 'b'},
                          {"viewsNeedDisplay", 'b'},
                          {"defaultButtonCell", '@'},
                          {"colorSpace", '@'}});
    Class window_class = window.finish();
    Builder panel("NSPanel", window_class);
    define_props(panel, {{"becomesKeyOnlyIfNeeded", 'b'}});
    panel.finish();

    Builder("NSScreen", root)
        .ivar("_impl")
        .method("dealloc", ak_dealloc)
        .cmethod("mainScreen", screen_main)
        .cmethod("screens", screen_all)
        .method("frame", screen_frame)
        .method("visibleFrame", screen_frame)
        .method("backingScaleFactor", screen_scale)
        .method("depth", screen_depth)
        .method("localizedName", screen_name)
        .method("maximumFramesPerSecond", screen_max_fps)
        .method("maximumRefreshInterval", screen_refresh_interval)
        .method("deviceDescription", screen_device_description)
        .method("safeAreaInsets", screen_safe_area)
        .finish();
}

}  // namespace nightcap::darwin::ak
