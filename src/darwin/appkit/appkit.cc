// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// AppKit as a host library: the classes, constants and functions the client
// binds, over the classes in appkit/.

#include "nightcap/darwin/appkit.h"

#include <iterator>
#include <map>
#include <string>

#include "ak.h"
#include "coretext/font_library.h"
#include "registry.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace ak {

void define_all() {
    define_core();
    define_app();
    define_controls();
    define_misc();
    define_gl();
}

}

namespace {

double g_version_number = 2299.0;

std::map<std::string, ak::Id>& constants() {
    static std::map<std::string, ak::Id> table;
    return table;
}

}

loader::HostLibrary make_appkit() {
    ensure_foundation_defined();
    loader::HostLibrary library{std::string(kAppKitInstallName)};
    for (const char* name :
         {"NSAlert",
          "NSAnimationContext",
          "NSApplication",
          "NSBitmapImageRep",
          "NSBox",
          "NSButton",
          "NSColor",
          "NSCursor",
          "NSEvent",
          "NSFont",
          "NSImage",
          "NSOpenGLContext",
          "NSOpenGLPixelFormat",
          "NSOpenPanel",
          "NSPanel",
          "NSPasteboard",
          "NSProgressIndicator",
          "NSResponder",
          "NSRunningApplication",
          "NSSavePanel",
          "NSScreen",
          "NSSearchField",
          "NSStackView",
          "NSTextField",
          "NSTextView",
          "NSTrackingArea",
          "NSView",
          "NSWindow",
          "NSWorkspace",
          "NSAppearance",
          "NSControl"}) {
        objc::Class cls = objc::class_named(name);
        define(library, std::string("_OBJC_CLASS_$_") + name, cls);
        define(library, std::string("_OBJC_METACLASS_$_") + name, cls->isa);
    }

    for (const char* name :
         {"NSApplicationDidChangeScreenParametersNotification", "NSDeviceRGBColorSpace", "NSDeviceSize",
          "NSModalPanelRunLoopMode", "NSStringPboardType", "NSAppearanceNameAqua", "NSAppearanceNameDarkAqua",
          "NSWindowDidBecomeKeyNotification", "NSWindowDidChangeBackingPropertiesNotification",
          "NSWindowDidChangeScreenNotification", "NSWindowDidDeminiaturizeNotification",
          "NSWindowDidMiniaturizeNotification", "NSWindowDidResignKeyNotification", "NSWindowDidResizeNotification",
          "NSWindowWillCloseNotification", "NSWindowWillEnterFullScreenNotification",
          "NSWindowWillExitFullScreenNotification"}) {
        constants()[std::string("_") + name] = ak::constant_string(name);
    }
    constants()["_NSPasteboardTypeString"] = ak::constant_string("public.utf8-plain-text");
    for (auto& [symbol, object] : constants()) define(library, symbol, &object);

    define(library, "_NSApp", ak::app_variable());
    define(library, "_NSAppKitVersionNumber", &g_version_number);
    define(library, "_NSApplicationMain", &ak::application_main);
    define(library, "_NSRectFill", &ak::rect_fill);
    static const char* const kWeights[] = {"_NSFontWeightUltraLight", "_NSFontWeightThin",   "_NSFontWeightLight",
                                           "_NSFontWeightRegular",    "_NSFontWeightMedium", "_NSFontWeightSemibold",
                                           "_NSFontWeightBold",       "_NSFontWeightHeavy",  "_NSFontWeightBlack"};
    for (std::size_t i = 0; i < std::size(kWeights); ++i)
        define(library, kWeights[i], const_cast<double*>(&text::kWeightSteps[i]));
    return library;
}

}  // namespace nightcap::darwin
