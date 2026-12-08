// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/carbon.h"

#include <cstdint>

#include "foundation/fnd.h"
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
    define(library, "_TISGetInputSourceProperty", &tis_get_input_source_property);
    define(library, "_LMGetKbdType", &lm_get_kbd_type);
    define(library, "_LMGetKbdLast", &lm_get_kbd_last);
    define(library, "_KBGetLayoutType", &kb_get_layout_type);
    return library;
}

}  // namespace nightcap::darwin
