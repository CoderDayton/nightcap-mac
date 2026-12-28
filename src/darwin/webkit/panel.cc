// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "webkit/panel.h"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cmath>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "nightcap/platform/mac_keys.h"
#include "nightcap/webview/panel_keys.h"

namespace nightcap::darwin::webkit {
namespace {

using namespace fnd;

constexpr webview::PanelSize kUnplaced{800, 600, 1};
constexpr std::uint32_t kArrow = 1;

std::unordered_map<Id, Panel*> g_panels;

Panel* panel_of(Id view) {
    const auto found = g_panels.find(view);
    return found != g_panels.end() ? found->second : nullptr;
}

// What NSView does, for a web view that isn't a panel.
template <typename R, typename... A>
R plain(Id self, Sel cmd, A... args) {
    static const Class base = objc::class_named("WKWebView")->superclass;
    return reinterpret_cast<R (*)(Id, Sel, A...)>(objc::find_imp(base, cmd))(self, cmd, args...);
}

signed char accepts_first_responder(Id self, Sel cmd) {
    return panel_of(self) != nullptr ? 1 : plain<signed char>(self, cmd);
}
template <bool kFocused>
signed char change_responder(Id self, Sel cmd) {
    if (Panel* panel = panel_of(self)) panel->focus(kFocused);
    return plain<signed char>(self, cmd);
}

std::uint32_t linux_button(Id event) {
    return BTN_LEFT + static_cast<std::uint32_t>(ak::number_prop(event, "buttonNumber"));
}
template <std::uint32_t kButton, bool kDown>
void mouse_button(Id self, Sel cmd, Id event) {
    if (Panel* panel = panel_of(self)) return panel->mouse(event, kButton != 0 ? kButton : linux_button(event), kDown);
    plain<void>(self, cmd, event);
}
template <void (Panel::*kTake)(Id)>
void take(Id self, Sel cmd, Id event) {
    if (Panel* panel = panel_of(self)) return (panel->*kTake)(event);
    plain<void>(self, cmd, event);
}
template <bool kDown>
void key_event(Id self, Sel cmd, Id event) {
    if (Panel* panel = panel_of(self)) return panel->key(event, kDown);
    plain<void>(self, cmd, event);
}
void paste_event(Id self, Sel, Id) {
    if (Panel* panel = panel_of(self)) panel->paste();
}

// NSTextInputClient, as far as an input method needs it. The page keeps the text itself.
NSRange selected_range(Id, Sel) { return {0, 0}; }
ak::Rect first_rect(Id self, Sel, NSRange, NSRange*) {
    const Panel* panel = panel_of(self);
    return panel != nullptr ? panel->caret() : ak::Rect{};
}
signed char has_marked_text(Id self, Sel) {
    const Panel* panel = panel_of(self);
    return panel != nullptr && panel->composing() ? 1 : 0;
}
void set_marked_text(Id self, Sel, Id text, NSRange selected, NSRange) {
    if (Panel* panel = panel_of(self)) panel->compose(utf8_of(text), selected);
}
void unmark_text(Id self, Sel) {
    if (Panel* panel = panel_of(self)) panel->finish_composing();
}
void insert_text(Id self, Sel, Id text, NSRange) {
    if (Panel* panel = panel_of(self)) panel->insert(utf8_of(text));
}

// How many UTF-8 bytes hold the first `units` UTF-16 units.
int utf8_bytes(std::string_view text, std::size_t units) {
    std::size_t at = 0;
    for (std::size_t seen = 0; at < text.size() && seen < units;) {
        const auto lead = static_cast<unsigned char>(text[at]);
        const std::size_t length = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
        seen += length == 4 ? 2 : 1;
        at += length;
    }
    return static_cast<int>(std::min(at, text.size()));
}

template <typename R, typename... A>
void add(const char* name, R (*method)(Id, Sel, A...)) {
    objc::class_add_method(objc::class_named("WKWebView"), objc::sel_register(name), reinterpret_cast<Imp>(method),
                           encode_method<R, A...>());
}

void add_methods() {
    add("acceptsFirstResponder", accepts_first_responder);
    add("becomeFirstResponder", change_responder<true>);
    add("resignFirstResponder", change_responder<false>);
    add("mouseDown:", mouse_button<BTN_LEFT, true>);
    add("mouseUp:", mouse_button<BTN_LEFT, false>);
    add("rightMouseDown:", mouse_button<BTN_RIGHT, true>);
    add("rightMouseUp:", mouse_button<BTN_RIGHT, false>);
    add("otherMouseDown:", mouse_button<0, true>);
    add("otherMouseUp:", mouse_button<0, false>);
    for (const char* name : {"mouseMoved:", "mouseDragged:", "rightMouseDragged:", "otherMouseDragged:"})
        add(name, take<&Panel::move>);
    add("scrollWheel:", take<&Panel::scroll>);
    add("keyDown:", key_event<true>);
    add("keyUp:", key_event<false>);
    add("flagsChanged:", take<&Panel::modifier_key>);
    add("paste:", paste_event);
    add("selectedRange", selected_range);
    add("firstRectForCharacterRange:actualRange:", first_rect);
    add("hasMarkedText", has_marked_text);
    add("setMarkedText:selectedRange:replacementRange:", set_marked_text);
    add("unmarkText", unmark_text);
    add("insertText:replacementRange:", insert_text);
}

// wp_cursor_shape_device_v1's shapes.
const char* cursor_named(std::uint32_t shape) {
    switch (shape) {
    case 4: return "pointingHandCursor";
    case 8: return "crosshairCursor";
    case 9: return "IBeamCursor";
    case 14:
    case 15: return "operationNotAllowedCursor";
    case 13:
    case 32: return "_moveCursor";
    case 16: return "openHandCursor";
    case 17: return "closedHandCursor";
    case 18:
    case 25:
    case 26:
    case 30: return "resizeLeftRightCursor";
    case 19:
    case 22:
    case 27:
    case 31: return "resizeUpDownCursor";
    case 20:
    case 24:
    case 28: return "_windowResizeNorthEastSouthWestCursor";
    case 21:
    case 23:
    case 29: return "_windowResizeNorthWestSouthEastCursor";
    default: return "arrowCursor";
    }
}

std::uint32_t event_flags(Id event) {
    return platform::WithoutKeySides(static_cast<std::uint32_t>(ak::number_prop(event, "modifierFlags")));
}

// The event flag a modifier key sets while it is held. Caps Lock has none: its flag is the lock.
std::uint32_t held_flag(std::uint32_t mac_key) {
    switch (mac_key) {
    case 56:
    case 60: return platform::kMacFlagShift;
    case 54:
    case 55: return platform::kMacFlagCommand;
    case 59:
    case 62: return platform::kMacFlagControl;
    case 58:
    case 61: return platform::kMacFlagOption;
    default: return 0;
    }
}

}  // namespace

std::string Panel::read_keymap() {
    const auto dead_keys = appkit_backend().dead_keys();
    compose_keys_.clear();
    return webview::panel_keymap([&](std::uint32_t key) {
        webview::KeyLevels levels = appkit_backend().key_characters(key);
        const auto dead = dead_keys.find(webview::linux_key(key).value_or(0));
        for (std::size_t i = 0; dead != dead_keys.end() && i < levels.size(); ++i) {
            if (dead->second[i] != 0) levels[i] = webview::kDeadKey | dead->second[i];
        }
        if (levels[0] == webview::kComposeKey) compose_keys_.insert(key);
        return levels;
    });
}

Result<std::unique_ptr<Panel>> Panel::open(Id view) {
    std::unique_ptr<Panel> panel(new Panel(view));
    Panel* const raw = panel.get();
    auto display = webview::PanelDisplay::open(
        kUnplaced, raw->read_keymap(),
        {.changed = [raw] { ak::overlay_changed(raw->view_, raw->display_->take_damage()); },
         .cursor = [raw](std::uint32_t shape) { raw->show_cursor(shape); },
         .clipboard = [] { return appkit_backend().clipboard(); },
         .copied = [](const std::string& text) { appkit_backend().set_clipboard(text); },
         .copied_image = [](const std::string& png) { appkit_backend().set_clipboard_image(png); }});
    if (!display) return fail(display.error().message);
    panel->display_ = std::move(*display);
    static const bool added = (add_methods(), true);
    (void)added;
    g_panels[view] = raw;
    ak::set_overlay(view, raw);
    // The view may hold the keys already: a page that crashed and loads again.
    if (Id window = ak::S(view).responder_of; window != nullptr && ak::S(window).key) panel->focus(true);
    return panel;
}

Panel::~Panel() {
    if (display_ == nullptr) return;
    pointer_left();
    g_panels.erase(view_);
    ak::set_overlay(view_, nullptr);
}

void Panel::placed(std::optional<ak::Size> size, double scale) {
    if (size) {
        display_->resize(
            {static_cast<int>(std::lround(size->width)), static_cast<int>(std::lround(size->height)), scale});
    }
    display_->set_visible(size.has_value());
}

void Panel::paint(std::uint32_t* pixels, int width, int height, int x, int y, graphics::Box box) {
    display_->draw({pixels, width, height, x, y}, box);
}

void Panel::pointer_left() {
    if (!std::exchange(pointer_inside_, false)) return;
    display_->leave();
    msg<void>(msg(as_id(objc::class_named("NSCursor")), "arrowCursor"), "set");
}

void Panel::show_cursor(std::uint32_t shape) {
    cursor_ = shape != 0 ? shape : kArrow;
    if (pointer_inside_) msg<void>(msg(as_id(objc::class_named("NSCursor")), cursor_named(cursor_)), "set");
}

// Empty while the page takes no text.
ak::Rect Panel::caret() const {
    const std::optional<graphics::Box> at = display_->caret();
    Id window = ak::S(view_).window;
    if (!at || window == nullptr) return {};
    const double height = at->y1 - at->y0;
    const bool flipped = msg<signed char>(view_, "isFlipped") != 0;
    const double y = flipped ? at->y0 : ak::S(view_).frame.size.height - at->y1;
    const ak::Rect in_view{{static_cast<double>(at->x0), y}, {static_cast<double>(at->x1 - at->x0), height}};
    return msg<ak::Rect>(
        window, "convertRectToScreen:", msg<ak::Rect>(view_, "convertRect:toView:", in_view, static_cast<Id>(nullptr)));
}

void Panel::compose(std::string text, NSRange selected) {
    composed_ = std::move(text);
    display_->compose(composed_, utf8_bytes(composed_, selected.location),
                      utf8_bytes(composed_, selected.location + selected.length));
}

void Panel::insert(std::string_view text) {
    composed_.clear();
    display_->insert(text);
}

void Panel::finish_composing() {
    if (const std::string text = std::exchange(composed_, {}); !text.empty()) display_->insert(text);
}

void Panel::focus(bool focused) {
    composed_.clear();
    modifier_keys_.clear();
    display_->set_focused(focused);
}

void Panel::follow_modifiers(Id event) {
    const std::uint32_t flags = event_flags(event);
    const bool alt_gr = (flags & platform::kMacFlagRightOption) != 0;
    held_ = ((flags & platform::kMacFlagShift) != 0 ? webview::kPanelShift : 0) |
            ((flags & platform::kMacFlagCommand) != 0 ? webview::kPanelControl : 0) |
            ((flags & platform::kMacFlagControl) != 0 ? webview::kPanelSuper : 0) |
            (alt_gr                                    ? webview::kPanelAltGr
             : (flags & platform::kMacFlagOption) != 0 ? webview::kPanelAlt
                                                       : 0);
    locked_ = (flags & platform::kMacFlagCapsLock) != 0 ? webview::kPanelLock : 0;
    display_->modifiers(held_, locked_);
}

void Panel::move(Id event) {
    const ak::Slot& in_window = ak::slot(event, "locationInWindow");
    const ak::Point at =
        msg<ak::Point, ak::Point, Id>(view_, "convertPoint:fromView:", {in_window.v[0], in_window.v[1]}, nullptr);
    const bool flipped = msg<signed char>(view_, "isFlipped") != 0;
    follow_modifiers(event);
    const bool entered = !std::exchange(pointer_inside_, true);
    display_->motion(at.x, flipped ? at.y : ak::S(view_).frame.size.height - at.y);
    if (entered) show_cursor(cursor_);
}

void Panel::mouse(Id event, std::uint32_t button, bool down) {
    move(event);
    display_->button(button, down);
}

void Panel::scroll(Id event) {
    move(event);
    const bool precise = ak::number_prop(event, "hasPreciseScrollingDeltas") != 0;
    // AppKit counts up and left as positive, and Nightcap's wheel notch as 2.
    const double unit = precise ? -1 : -0.5;
    display_->scroll(ak::number_prop(event, "scrollingDeltaX") * unit, ak::number_prop(event, "scrollingDeltaY") * unit,
                     precise);
}

void Panel::key(Id event, bool down) {
    follow_modifiers(event);
    if (const auto key = webview::linux_key(static_cast<std::uint32_t>(ak::number_prop(event, "keyCode"))))
        display_->key(*key, down);
}

// The event names the key, not whether it went down: with its flag clear, no key of that kind is held. A key without
// a flag, such as Compose, goes down and up in turn.
void Panel::modifier_key(Id event) {
    follow_modifiers(event);
    const auto mac_key = static_cast<std::uint32_t>(ak::number_prop(event, "keyCode"));
    const auto key = webview::linux_key(mac_key);
    if (!key) return;
    const std::uint32_t flag = compose_keys_.contains(mac_key) ? 0 : held_flag(mac_key);
    const bool held = flag == 0 || (event_flags(event) & flag) != 0;
    const bool down = held && modifier_keys_.insert(*key).second;
    // Held since before the page had the keys, so the page never saw it go down.
    if (!down && modifier_keys_.erase(*key) == 0) return;
    display_->key(*key, down);
}

void Panel::paste() {
    display_->modifiers(webview::kPanelControl, 0);
    display_->key(KEY_V, true);
    display_->key(KEY_V, false);
    display_->modifiers(held_, locked_);
}

}  // namespace nightcap::darwin::webkit
