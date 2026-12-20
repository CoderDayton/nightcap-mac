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
    define_menus();
    define_misc();
    define_gl();
}

}

namespace {

double g_version_number = 2299.0;

// The low byte is bits per sample; 0x200 is RGB, as in NSWindowDepthTwentyfourBitRGB (0x208).
std::int64_t bits_per_pixel_from_depth(std::int32_t depth) {
    const std::int64_t sample = depth & 0xff;
    return ((depth >> 8) & 0xf) == 2 ? sample * 3 : sample;
}
constexpr std::int32_t kGrayDepth = 0x100, kRgbDepth = 0x200, kCmykDepth = 0x400;
std::int64_t bits_per_sample_from_depth(std::int32_t depth) { return depth & 0xff; }
ak::Id color_space_from_depth(std::int32_t depth) {
    switch (depth & 0xf00) {
    case kGrayDepth: return ak::constant_string("NSCalibratedWhiteColorSpace");
    case kCmykDepth: return ak::constant_string("NSDeviceCMYKColorSpace");
    default: return ak::constant_string("NSCalibratedRGBColorSpace");
    }
}
// Only 8, 16 and 32 bits per sample exist as window depths.
std::int32_t best_depth(ak::Id space, std::int64_t bps, std::int64_t, bool, bool* exact) {
    const std::string name = space != nullptr ? fnd::utf8_of(space) : "";
    const std::int32_t model = name.find("White") != std::string::npos || name.find("Black") != std::string::npos
                                   ? kGrayDepth
                               : name.find("CMYK") != std::string::npos ? kCmykDepth
                                                                        : kRgbDepth;
    const std::int32_t sample = bps > 16 ? 32 : bps > 8 ? 16 : 8;
    if (exact != nullptr) *exact = bps == 0 || bps == sample;
    return model | sample;
}
void beep() {}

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
          "NSControl",
          "NSMenu",
          "NSMenuItem",
          "NSCell",
          "NSButtonCell",
          "NSPopUpButtonCell",
          "NSStepperCell",
          "NSPopUpButton",
          "NSComboBox",
          "NSSlider",
          "NSScroller",
          "NSSplitView",
          "NSStatusBar",
          "NSColorPanel",
          "NSFontPanel",
          "NSPrintPanel",
          "NSPageLayout",
          "NSShadow",
          "NSColorSpace",
          "NSGraphicsContext",
          "NSFontManager",
          "NSPrintInfo",
          "NSDraggingItem",
          "NSTextInputContext",
          "NSWorkspaceOpenConfiguration"}) {
        objc::Class cls = objc::class_named(name);
        define(library, std::string("_OBJC_CLASS_$_") + name, cls);
        define(library, std::string("_OBJC_METACLASS_$_") + name, cls->isa);
    }

    for (const char* name :
         {"NSApplicationDidChangeScreenParametersNotification",
          "NSDeviceRGBColorSpace",
          "NSDeviceSize",
          "NSModalPanelRunLoopMode",
          "NSStringPboardType",
          "NSAppearanceNameAqua",
          "NSAppearanceNameDarkAqua",
          "NSWindowDidBecomeKeyNotification",
          "NSWindowDidChangeBackingPropertiesNotification",
          "NSWindowDidChangeScreenNotification",
          "NSWindowDidDeminiaturizeNotification",
          "NSWindowDidMiniaturizeNotification",
          "NSWindowDidResignKeyNotification",
          "NSWindowDidResizeNotification",
          "NSWindowDidMoveNotification",
          "NSWindowWillCloseNotification",
          "NSWindowWillEnterFullScreenNotification",
          "NSWindowWillExitFullScreenNotification",
          "NSApplicationDidFinishLaunchingNotification",
          "NSDeviceCMYKColorSpace",
          "NSNamedColorSpace",
          "NSPatternColorSpace",
          "NSWindowDidEnterFullScreenNotification",
          "NSWindowDidExitFullScreenNotification",
          "NSWindowDidUpdateNotification",
          "NSWorkspaceDidWakeNotification",
          "NSWorkspaceScreensDidSleepNotification",
          "NSWorkspaceScreensDidWakeNotification",
          "NSWorkspaceWillSleepNotification",
          "NSApplicationWillBecomeActiveNotification",
          "NSApplicationWillResignActiveNotification",
          "NSColorPanelColorDidChangeNotification",
          "NSPreferredScrollerStyleDidChangeNotification",
          "NSSystemColorsDidChangeNotification",
          "NSTextInputContextKeyboardSelectionDidChangeNotification",
          "NSWindowDidEndLiveResizeNotification",
          "NSWindowWillStartLiveResizeNotification",
          "NSColorPboardType",
          "NSFileContentsPboardType",
          "NSFilenamesPboardType",
          "NSFilesPromisePboardType",
          "NSFontPboardType",
          "NSHTMLPboardType",
          "NSInkTextPboardType",
          "NSMultipleTextSelectionPboardType",
          "NSPDFPboardType",
          "NSPostScriptPboardType",
          "NSRTFDPboardType",
          "NSRTFPboardType",
          "NSRulerPboardType",
          "NSTabularTextPboardType",
          "NSTIFFPboardType",
          "NSURLPboardType",
          "NSVCardPboardType"}) {
        constants()[std::string("_") + name] = ak::constant_string(name);
    }
    // Apple's values are "AX" and the name between the prefix and the kind: NSAccessibilityButtonRole is "AXButton".
    for (std::string_view name :
         {"NSAccessibilityApplicationRole",
          "NSAccessibilityButtonRole",
          "NSAccessibilityCheckBoxRole",
          "NSAccessibilityColorWellRole",
          "NSAccessibilityColumnRole",
          "NSAccessibilityComboBoxRole",
          "NSAccessibilityGroupRole",
          "NSAccessibilityGrowAreaRole",
          "NSAccessibilityImageRole",
          "NSAccessibilityIncrementorRole",
          "NSAccessibilityLinkRole",
          "NSAccessibilityListRole",
          "NSAccessibilityMenuBarRole",
          "NSAccessibilityMenuButtonRole",
          "NSAccessibilityMenuItemRole",
          "NSAccessibilityMenuRole",
          "NSAccessibilityPopUpButtonRole",
          "NSAccessibilityProgressIndicatorRole",
          "NSAccessibilityRadioButtonRole",
          "NSAccessibilityRowRole",
          "NSAccessibilityScrollBarRole",
          "NSAccessibilitySliderRole",
          "NSAccessibilitySplitGroupRole",
          "NSAccessibilitySplitterRole",
          "NSAccessibilityStaticTextRole",
          "NSAccessibilityTableRole",
          "NSAccessibilityTextAreaRole",
          "NSAccessibilityTextFieldRole",
          "NSAccessibilityToolbarRole",
          "NSAccessibilityUnknownRole",
          "NSAccessibilityValueIndicatorRole",
          "NSAccessibilityWindowRole",
          "NSAccessibilitySearchFieldSubrole",
          "NSAccessibilitySecureTextFieldSubrole",
          "NSAccessibilityChildrenAttribute",
          "NSAccessibilityFocusedAttribute",
          "NSAccessibilitySelectedTextRangeAttribute",
          "NSAccessibilityValueAttribute",
          "NSAccessibilityAttributedStringForRangeParameterizedAttribute",
          "NSAccessibilityBoundsForRangeParameterizedAttribute",
          "NSAccessibilityLineForIndexParameterizedAttribute",
          "NSAccessibilityRangeForLineParameterizedAttribute",
          "NSAccessibilityRangeForPositionParameterizedAttribute",
          "NSAccessibilityStringForRangeParameterizedAttribute",
          "NSAccessibilityStyleRangeForIndexParameterizedAttribute",
          "NSAccessibilityDecrementAction",
          "NSAccessibilityIncrementAction",
          "NSAccessibilityPressAction",
          "NSAccessibilityRaiseAction",
          "NSAccessibilityShowMenuAction",
          "NSAccessibilityFocusedUIElementChangedNotification",
          "NSAccessibilitySelectedTextChangedNotification",
          "NSAccessibilityTitleChangedNotification",
          "NSAccessibilityUIElementDestroyedNotification",
          "NSAccessibilityValueChangedNotification"}) {
        std::string_view core = name.substr(std::string_view("NSAccessibility").size());
        for (std::string_view kind :
             {"ParameterizedAttribute", "Attribute", "Subrole", "Role", "Action", "Notification"}) {
            if (core.ends_with(kind)) {
                core.remove_suffix(kind.size());
                break;
            }
        }
        constants()["_" + std::string(name)] = ak::constant_string(("AX" + std::string(core)).c_str());
    }
    for (const auto& [name, value] : std::initializer_list<std::pair<const char*, const char*>>{
             {"NSPasteboardTypeString", "public.utf8-plain-text"},
             {"NSForegroundColorAttributeName", "NSColor"},
             {"NSShadowAttributeName", "NSShadow"},
             {"NSFontAttributeName", "NSFont"},
             {"NSObliquenessAttributeName", "NSObliqueness"},
             {"NSUnderlineColorAttributeName", "NSUnderlineColor"},
             {"NSUnderlineStyleAttributeName", "NSUnderline"},
             {"NSDocumentTypeDocumentAttribute", "DocumentType"},
             {"NSHTMLTextDocumentType", "NSHTML"},
             {"NSRTFTextDocumentType", "NSRTF"},
             {"NSImageNameApplicationIcon", "NSApplicationIcon"},
             {"NSPasteboardNameDrag", "Apple CFPasteboard drag"}}) {
        constants()[std::string("_") + name] = ak::constant_string(value);
    }
    for (auto& [symbol, object] : constants()) define(library, symbol, &object);

    define(library, "_NSApp", ak::app_variable());
    define(library, "_NSAppKitVersionNumber", &g_version_number);
    define(library, "_NSApplicationMain", &ak::application_main);
    define(library, "_NSRectFill", &ak::rect_fill);
    define(library, "_NSBitsPerPixelFromDepth", &bits_per_pixel_from_depth);
    define(library, "_NSBitsPerSampleFromDepth", &bits_per_sample_from_depth);
    define(library, "_NSColorSpaceFromDepth", &color_space_from_depth);
    define(library, "_NSBestDepth", &best_depth);
    define(library, "_NSBeep", &beep);
    static const char* const kWeights[] = {"_NSFontWeightUltraLight", "_NSFontWeightThin",   "_NSFontWeightLight",
                                           "_NSFontWeightRegular",    "_NSFontWeightMedium", "_NSFontWeightSemibold",
                                           "_NSFontWeightBold",       "_NSFontWeightHeavy",  "_NSFontWeightBlack"};
    for (std::size_t i = 0; i < std::size(kWeights); ++i)
        define(library, kWeights[i], const_cast<double*>(&text::kWeightSteps[i]));
    return library;
}

}  // namespace nightcap::darwin
