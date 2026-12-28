// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/carbon.h"

#include <cstdint>

#include "appkit/ak.h"
#include "foundation/fnd.h"
#include "nightcap/platform/mac_keys.h"
#include "keyboard.h"
#include "registry.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using fnd::Id;

constexpr std::uint8_t kAnsiKeyboard = 40;
constexpr std::uint8_t kIsoKeyboard = 41;
constexpr std::uint8_t kJisKeyboard = 42;
constexpr std::int32_t kLayoutAnsi = 0x414e5349;
constexpr std::int32_t kLayoutIso = 0x49534f20;
constexpr std::int32_t kLayoutJis = 0x4a495320;

Id g_languages_key = nullptr;
Id g_layout_key = nullptr;
Id g_changed_notification = nullptr;

struct HIRect {
    double x, y, width, height;
};

objc::Class shape_class() {
    static objc::Class cls = fnd::Builder("NCHIShape", &objc::g_nsobject_class)
                                 .ivar("_impl")
                                 .method(
                                     "dealloc",
                                     +[](Id self, objc::Sel) {
                                         delete fnd::state<HIRect>(self);
                                         fnd::state_slot(self) = nullptr;
                                         objc::instance_dispose(self);
                                     })
                                 .finish();
    return cls;
}

// Mac window chrome is never drawn here: frames and widgets draw nothing, and every window region is its
// content rect.
std::int32_t draw_window_frame(const HIRect* content, const void*, void*, std::uint32_t, HIRect* title) {
    if (title != nullptr) *title = content != nullptr ? HIRect{content->x, content->y, content->width, 0} : HIRect{};
    return 0;
}
std::int32_t draw_title_bar_widget(const HIRect*, const void*, void*, std::uint32_t) { return 0; }
std::int32_t get_window_shape(const HIRect* content, const void*, std::uint16_t, Id* shape) {
    if (content == nullptr || shape == nullptr) return -50;
    *shape = fnd::make_instance(shape_class());
    fnd::state_slot(*shape) = new HIRect(*content);
    return 0;
}

// An input source is a dictionary of its properties.
Id copy_input_source() {
    static const Id languages = objc::retain(fnd::array_from({fnd::constant_string("en")}));
    static const Id layout = [] {
        // Opaque to the client, which only passes it to UCKeyTranslate.
        return objc::retain(fnd::data_from(kKeyboardLayoutMagic, kKeyboardLayoutMagicSize));
    }();
    return objc::retain(fnd::dictionary_from({{g_languages_key, languages}, {g_layout_key, layout}}));
}

Id tis_copy_current_keyboard_input_source() { return copy_input_source(); }
Id tis_copy_current_keyboard_layout_input_source() { return copy_input_source(); }
// No input method is active, so there is no override; Qt falls back to the current layout.
Id tis_copy_input_method_keyboard_layout_override() { return nullptr; }

Id tis_get_input_source_property(Id source, Id key) {
    return source != nullptr ? fnd::msg<Id>(source, "objectForKey:", key) : nullptr;
}

std::uint8_t lm_get_kbd_type() { return kAnsiKeyboard; }
std::uint8_t lm_get_kbd_last() { return kAnsiKeyboard; }

std::int32_t kb_get_layout_type(std::int16_t keyboard_type) {
    if (keyboard_type == kIsoKeyboard) return kLayoutIso;
    if (keyboard_type == kJisKeyboard) return kLayoutJis;
    return kLayoutAnsi;
}

}  // namespace

// Carbon's bits: cmdKey 0x100, shiftKey 0x200, alphaLock 0x400, optionKey 0x800, controlKey 0x1000.
std::uint32_t get_current_key_modifiers() {
    const std::uint32_t flags = ak::current_modifier_flags();
    return ((flags & platform::kMacFlagCommand) != 0 ? 0x100u : 0u) |
           ((flags & platform::kMacFlagShift) != 0 ? 0x200u : 0u) |
           ((flags & platform::kMacFlagCapsLock) != 0 ? 0x400u : 0u) |
           ((flags & platform::kMacFlagOption) != 0 ? 0x800u : 0u) |
           ((flags & platform::kMacFlagControl) != 0 ? 0x1000u : 0u);
}

bool hi_shape_bounds(const void* shape, double bounds[4]) {
    Id object = static_cast<Id>(const_cast<void*>(shape));
    if (object == nullptr || objc::class_of(object) != shape_class()) return false;
    const HIRect& rect = *fnd::state<HIRect>(object);
    bounds[0] = rect.x, bounds[1] = rect.y, bounds[2] = rect.width, bounds[3] = rect.height;
    return true;
}

loader::HostLibrary make_carbon() {
    ensure_foundation_defined();
    g_languages_key = fnd::constant_string("TISPropertyInputSourceLanguages");
    g_layout_key = fnd::constant_string("TISPropertyUnicodeKeyLayoutData");
    g_changed_notification = fnd::constant_string("com.apple.Carbon.TISNotifySelectedKeyboardInputSourceChanged");

    loader::HostLibrary library{std::string(kCarbonInstallName)};
    define(library, "_kTISPropertyInputSourceLanguages", &g_languages_key);
    define(library, "_kTISPropertyUnicodeKeyLayoutData", &g_layout_key);
    define(library, "_kTISNotifySelectedKeyboardInputSourceChanged", &g_changed_notification);
    define(library, "_TISCopyCurrentKeyboardInputSource", &tis_copy_current_keyboard_input_source);
    define(library, "_TISCopyCurrentKeyboardLayoutInputSource", &tis_copy_current_keyboard_layout_input_source);
    define(library, "_TISCopyInputMethodKeyboardLayoutOverride", &tis_copy_input_method_keyboard_layout_override);
    define(library, "_TISGetInputSourceProperty", &tis_get_input_source_property);
    define(library, "_GetCurrentKeyModifiers", &get_current_key_modifiers);
    define(library, "_LMGetKbdType", &lm_get_kbd_type);
    define(library, "_LMGetKbdLast", &lm_get_kbd_last);
    define(library, "_KBGetLayoutType", &kb_get_layout_type);
    define(library, "_HIThemeDrawWindowFrame", &draw_window_frame);
    define(library, "_HIThemeDrawTitleBarWidget", &draw_title_bar_widget);
    define(library, "_HIThemeGetWindowShape", &get_window_shape);
    return library;
}

}  // namespace nightcap::darwin
