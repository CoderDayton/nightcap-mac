// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <forward_list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "foundation/fnd.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/graphics/damage.h"

namespace nightcap::darwin::ak {

using namespace fnd;

struct Point {
    double x = 0, y = 0;
};
struct Size {
    double width = 0, height = 0;
};
struct Rect {
    Point origin;
    Size size;
};
struct Insets {
    double top = 0, left = 0, bottom = 0, right = 0;
};

}

namespace nightcap::darwin::fnd {
template <>
struct Enc<ak::Point> {
    static constexpr const char* code = "{CGPoint=dd}";
    static constexpr std::size_t size = sizeof(ak::Point);
};
template <>
struct Enc<ak::Size> {
    static constexpr const char* code = "{CGSize=dd}";
    static constexpr std::size_t size = sizeof(ak::Size);
};
template <>
struct Enc<ak::Rect> {
    static constexpr const char* code = "{CGRect={CGPoint=dd}{CGSize=dd}}";
    static constexpr std::size_t size = sizeof(ak::Rect);
};
template <>
struct Enc<ak::Insets> {
    static constexpr const char* code = "{NSEdgeInsets=dddd}";
    static constexpr std::size_t size = sizeof(ak::Insets);
};
}

namespace nightcap::darwin::ak {

struct Obj {
    virtual ~Obj() = default;
};

struct Slot {
    double v[4] = {};
    Id obj = nullptr;
};

// One state record serves every AppKit class: geometry and links for views and
// windows, plus a bag of named properties for everything else.
struct State : Obj {
    ~State() override;
    std::vector<std::pair<const char*, Slot>> slots;
    // Weak references, which stay registered at their address.
    std::forward_list<std::pair<const char*, Id>> links;
    Rect frame, bounds;
    Id superview = nullptr;
    Id window = nullptr;
    Id next_responder = nullptr;
    Id delegate = nullptr;
    Id content_view = nullptr;
    // Not retained; set it with set_first_responder(). Never dangles: a freed one gives way to the window.
    Id first_responder = nullptr;
    // On a view: the window it is the first responder of. Not retained; cleared when that window goes away.
    Id responder_of = nullptr;
    // Not retained and never cleared when the parent closes: check open_windows() before using it.
    Id parent_window = nullptr;
    // On a window shown as a popup: the window it is attached to. Not retained; cleared when that window closes.
    Id popup_of = nullptr;
    // On an open dialog: the window it stays above. Not retained; cleared when either is hidden.
    Id dialog_of = nullptr;
    // On a layer: the view it was set on. Not retained; the view clears it.
    Id layer_host = nullptr;
    std::vector<Id> subviews;
    std::vector<Id> monitors;
    std::vector<Id> tracking_areas;
    std::vector<Id> cursor_rects;
    std::string title;
    std::uint64_t style_mask = 0;
    int backend_id = 0;
    int number = 0;
    bool visible = false;
    bool key = false;
    bool miniaturized = false;
    bool zoomed = false;
    double told_scale = 1;
    std::size_t told_display = 0;
    bool told_zoomed = false;  // the window system's maximize, as last told to the client
    bool fullscreen = false;
    bool own_title_bar = false;  // it draws its own title bar, and has no frame
    bool shadow = false;
    bool layer_dirty = false;  // on a view: its layer, if any, is to be displayed
    bool solid = false;        // on a view: when last drawn, it left nothing under it showing
};

State& S(Id self);
inline Rect rect_of(double x, double y, double w, double h) { return Rect{{x, y}, {w, h}}; }

// Property tables: kind is one of b(ool) i(nteger) d(ouble) @(object) r(ect)
// s(ize) p(oint) e(dge insets) w(eak object, see link_prop). The key is the property name.
struct Prop {
    const char* name;
    char kind;
    const char* getter = nullptr;
};
void define_props(Builder& builder, std::initializer_list<Prop> props);
const char* intern_key(std::string_view key);
Slot& slot_in(State& state, const char* interned_key);
Slot& slot(Id self, const char* key);
Id object_prop(Id self, const char* key);
void set_object_prop(Id self, const char* key, Id value);
// A delegate or target: weak in Studio, as on macOS. The Player's stay retained.
Id link_prop(Id self, const char* key);
void set_link_prop(Id self, const char* key, Id value);
double number_prop(Id self, const char* key);
void set_number_prop(Id self, const char* key, double value);

void ak_dealloc(Id self, Sel);
void add_fallback(Builder& builder);
Id display_link_create(Id target, Sel selector, Id view);
double view_refresh_hz(Id view);

void post(const char* name, Id object);
Id notification_name(const char* name);
bool responds(Id object, const char* selector);
void tell_delegate(Id owner, const char* selector, Id argument);

Id window_for_backend(int backend_id);
// The backend window of the view `layer` is set on; 0 when it has none.
int layer_backend_window(Id layer);
// False when what is behind that view's window shows through where nothing draws.
bool layer_window_opaque(Id layer);
// A Metal layer's opacity changed, or the layer goes away (`opaque`).
void note_layer_opaque(Id layer, bool opaque);
// Where that view shows in its window's content area, in points from the top-left; false while it doesn't show.
bool layer_place(Id layer, Rect& out);
// Each ancestor's index among its siblings, top first: views sort after those they draw over.
std::vector<std::size_t> layer_depth(Id layer);
std::vector<std::size_t> view_depth(Id view);
int view_backend_window(Id view);
// What its ancestors leave of a view, placed as `layer_place` does. False if nothing shows.
bool view_shown(Id view, Rect& out);
// Draws the windows marked for display since the last pass: drawRect: on each view that draws itself, then the
// window's canvas goes on screen. One relaxed load when none is marked.
void display_dirty_windows();
// While a view has focus: its window's canvas (premultiplied ARGB, `width` x `height` pixels, `scale` per point),
// and the view's frame in points from the window's top-left. Drawing adds the pixels it changed to `damage`: only
// those are copied and shown.
struct FocusTarget {
    std::uint32_t* pixels;
    int width, height;
    double scale;
    Rect view;
    bool flipped;
    graphics::Damage* damage;
    // What blended drawing goes over, in place of what is there already.
    std::optional<std::uint32_t> under;
    std::span<const graphics::Box> over = {};  // In pixels, what solid views will draw over before this shows.
};
std::optional<FocusTarget> focus_target();
// The focused view drew `box`, in pixels.
void note_drawn(const graphics::Box& box, bool solid);

// Another process's picture for a view. It is painted as its window goes on screen, over all that drew there: Qt
// repaints its own background under a view it didn't make.
class Overlay {
public:
    struct Picture {
        const std::uint32_t* pixels;
        int width, height;
        bool opaque;
    };
    virtual ~Overlay() = default;
    // Pixels of its own, shown over the views under it instead of being painted with the window.
    virtual std::optional<Picture> picture() const { return std::nullopt; }
    virtual void placed(std::optional<Size> size, double scale) = 0;
    // `width` x `height` premultiplied ARGB pixels; the view's top-left is at (x, y) and `box` counts from there.
    virtual void paint(std::uint32_t* pixels, int width, int height, int x, int y, graphics::Box box) = 0;
    virtual void pointer_left() = 0;
    virtual void keys_left() = 0;
    virtual void keyboard_layout_changed() = 0;
};
// Neither is retained; null takes it off, which the view's owner does before the view goes.
void set_overlay(Id view, Overlay* overlay);
// Whether one of backend `window`'s views on screen has an overlay.
bool shows_overlay(int window);
// `damage` is in pixels from the view's top-left.
void overlay_changed(Id view, const graphics::Damage& damage);
// The view the pointer's events go to, or null once it has left the window.
void note_pointer_view(Id view);
void note_keyboard_layout();
Id main_window();
Id key_window();
// The window that gets keys sent to `window`: a tool window open over it, or itself.
Id key_holder(Id window);
// Moves key between a window and the tool windows open over it, as a click does.
void follow_click(Id window);
// Whether a menu or drop-down is open over `window`. Tooltips and tool windows don't count.
bool menu_is_open_over(Id window);
void note_menu_opened(Id over);
// Moves an open popup to a frame origin and tells the client. False for any other window.
bool move_popup(Id window, Point origin);
// Whether this window's edges are ours to drag, and its new frame while the user drags it.
bool has_edges(Id window);
void set_dragged_frame(Id window, Rect frame);
// What a window that draws its own title bar has behind it, as 0xRRGGBB.
std::uint32_t title_bar_color(Id window);
// -performWindowDragWithEvent:. Only popups and windows that draw their own title bar move.
void start_window_drag(Id window, Sel, Id event);
const std::vector<Id>& open_windows();
bool any_window_visible();
void note_window_closed();
// Whether a dialog or sheet keeps the user from `window`.
bool blocked_by_modal(Id window);
bool is_open(Id window);
// Ties a dialog about to show to `owner`, or with none to the window in use. Studio only.
void open_dialog_over(Id dialog, Id owner = nullptr);
void open_in_app(std::string link, std::string_view origin);
bool open_in_browser(const std::string& url);
// Asked when a window is ordered in or out; true when another process shows its content, so its
// backend window stays hidden.
using HostedWindowHandler = bool (*)(Id window, bool shown);
void set_hosted_window_handler(HostedWindowHandler handler);
// The open window `window` is a child of, as another process can parent to it.
struct ParentSurface {
    std::string handle;
    int width = 0, height = 0;
};
std::optional<ParentSurface> parent_surface(Id window);
void forget_drag_target(Id view);
void note_focus_changed();
void window_deliver(Id window, const appkit::RawEvent& event);
// Shows each visible window's content `shorter` points shorter than its backend window.
void refit_open_windows(int shorter);
// Whether a first responder is Studio's Qt view.
bool is_qt_input(Id responder);
void text_input_focus_changed();
void text_input_follow_text_box();
void text_input_qt_focus_moved();
// Drop, or keep, what an input method is still composing. False when it wasn't composing.
bool text_input_discard();
bool text_input_finish();
void text_input_caret_moved(Id view);
void text_input_forget(Id object);
void text_input_deliver(Id window, const appkit::RawEvent& event);
Point window_to_screen(Id window, Point p);
double screen_height();
// The host's displays, main first, refreshed at most once a second.
std::vector<appkit::Display> screen_displays(bool fresh = false);
// NSEvent modifier flags of the last input event.
std::uint32_t current_modifier_flags();
std::optional<Point> key_window_centre();
bool is_key_window_centre(double global_x, double global_y);
void note_centre_warp(double global_x, double global_y);
void clear_centre_warp();
// On macOS the first motion after a warp includes it. Studio warps the pointer and then locks it, and takes the warp
// off the first motion it gets.
void note_warp_before_lock(double global_x, double global_y);
void take_warp_before_lock();
// CoreGraphics' global space: y counts down from the main display's top.
Point pointer_from_top_left();
void define_all();
void define_core();
void define_app();
void define_misc();
void define_controls();
void define_menus();
void define_gl();

Id* app_variable();
bool load_main_nib(Id app);
void app_pump(int timeout_ms);
// Drops input until `done`. With `keep_running` the main run loop and drawing go on meanwhile, and only closing waits;
// without it every window event waits.
void app_wait_modal(const std::atomic<bool>& done, bool keep_running = false);
void app_run_until(const bool& done);
int application_main(int argc, char** argv);

// Straight-alpha RGBA, one pixel per point.
struct Picture {
    std::vector<unsigned char> rgba;
    int width = 0, height = 0;
};
std::optional<Picture> drag_picture(Id image, Point& hot);
void show_current_cursor();
struct DragInput {
    enum class Kind : std::uint8_t { kHover, kMove, kDown, kUp, kEscape, kKeyDown, kFlags, kOther };
    Kind kind = Kind::kOther;
    Point at;
};
bool drag_active();
// True when a drag used the event up, so the window must not get it.
bool drag_takes(const DragInput& input, Id window, Id event);
void drop_from_outside(Id window, const appkit::RawEvent& event);
void fill_drag_board(const std::vector<std::string>& files, const std::string& text);
void add_drag_methods(Builder& builder);
void define_drag_info();
std::uint64_t pressed_buttons();
void set_current_event(Id event);
void forget_held_views();
Id window_under(Id window, Point at);

void gl_view_changed(Id view);
void rect_fill(Rect rect);

}
