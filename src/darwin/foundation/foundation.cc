// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/foundation.h"

#include <unistd.h>

#include <cstdarg>
#include <deque>
#include <cstdio>
#include <ctime>
#include <mutex>

#include "fnd_string.h"
#include "fnd_url.h"
#include "registry.h"

namespace nightcap::darwin::ak {
void define_all();
}

namespace nightcap::darwin::fnd {}

namespace nightcap::darwin {
void ensure_foundation_defined();
}

namespace nightcap::darwin {
namespace {

using namespace fnd;

struct Rect {
    double x, y, width, height;
};
struct Point {
    double x, y;
};
struct Size {
    double width, height;
};

void ns_logv(Id format, std::va_list args) {
    const std::string text = format_utf8(utf8_of(format), args);
    std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_r(&now, &local);
    char stamp[64];
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", &local);
    std::fprintf(stderr, "%s %d NSLog: %s\n", stamp, static_cast<int>(getpid()), text.c_str());
}
void ns_log(Id format, ...) {
    std::va_list args;
    va_start(args, format);
    ns_logv(format, args);
    va_end(args);
}
Id ns_string_from_class(objc::Class cls) { return cls == nullptr ? nullptr : string_utf8(objc::class_name_of(cls)); }
objc::Class ns_class_from_string(Id name) { return name == nullptr ? nullptr : objc::class_named(utf8_pointer(name)); }
Id ns_string_from_selector(objc::Sel sel) { return sel == nullptr ? nullptr : string_utf8(sel); }
objc::Sel ns_selector_from_string(Id name) {
    return name == nullptr ? nullptr : objc::sel_register(utf8_pointer(name));
}
Id ns_search_paths(std::int64_t directory, std::uint64_t, bool) { return array_from({fnd::search_path(directory)}); }
Id ns_home_directory() {
    const char* home = std::getenv("HOME");
    return string_utf8(home != nullptr ? home : "/");
}
Id ns_temporary_directory() { return string_utf8("/tmp/"); }
Rect ns_inset_rect(Rect r, double dx, double dy) { return {r.x + dx, r.y + dy, r.width - 2 * dx, r.height - 2 * dy}; }
bool ns_point_in_rect(Point p, Rect r) {
    return p.x >= r.x && p.y >= r.y && p.x < r.x + r.width && p.y < r.y + r.height;
}
// Flipped views own their top edge instead of their bottom one.
bool ns_mouse_in_rect(Point p, Rect r, bool flipped) {
    const bool vertical = flipped ? p.y >= r.y && p.y < r.y + r.height : p.y > r.y && p.y <= r.y + r.height;
    return p.x >= r.x && p.x < r.x + r.width && vertical;
}
bool ns_is_empty_rect(Rect r) { return !(r.width > 0 && r.height > 0); }
bool ns_equal_rects(Rect a, Rect b) { return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height; }
Rect ns_union_rect(Rect a, Rect b) {
    if (ns_is_empty_rect(a)) return ns_is_empty_rect(b) ? Rect{} : b;
    if (ns_is_empty_rect(b)) return a;
    const double x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.x + a.width, b.x + b.width) - x, std::max(a.y + a.height, b.y + b.height) - y};
}
// Apple's form: the four code characters between single quotes.
Id ns_file_type_for_hfs_type_code(std::uint32_t code) {
    std::string text = "'";
    for (int shift = 24; shift >= 0; shift -= 8) text += static_cast<char>((code >> shift) & 0xff);
    return string_utf8(text + "'");
}

Rect g_zero_rect{};
Size g_zero_size{};
const double g_zero_point[2] = {0, 0};
std::map<std::string, Id>& constants() {
    static std::map<std::string, Id> table;
    return table;
}

void define_all() {
    objc::register_root_class();
    define_core();
    define_strings();
    define_values();
    define_collections();
    define_attributed_strings();
    define_dictionaries();
    define_data();
    define_system();
    define_extra();
    define_url();
    define_net();
    define_files();
    define_tasks();
    define_bundle();
    define_misc();
    define_date_formatter();
    define_runloop();
    define_kvo();
    define_gamecontroller();
    define_coreml();
    define_notifications();
    define_capture();
    ak::define_all();
    define_webkit();
    // Apple's values: the error and cookie keys differ from their symbol names.
    const std::pair<const char*, const char*> keyed[] = {
        {"NSLocalizedDescriptionKey", "NSLocalizedDescription"},
        {"NSUnderlyingErrorKey", "NSUnderlyingError"},
        {"NSHTTPCookieDiscard", "Discard"},
        {"NSHTTPCookieDomain", "Domain"},
        {"NSHTTPCookieExpires", "Expires"},
        {"NSHTTPCookieName", "Name"},
        {"NSHTTPCookieOriginURL", "OriginURL"},
        {"NSHTTPCookiePath", "Path"},
        {"NSHTTPCookieSecure", "Secure"},
        {"NSHTTPCookieValue", "Value"},
        {"NSHTTPCookieVersion", "Version"}};
    for (const auto& [name, value] : keyed) constants()[std::string("_") + name] = constant_string(value);
    for (const char* name :
         {"NSArgumentDomain", "NSProcessInfoPowerStateDidChangeNotification",
          "NSProcessInfoThermalStateDidChangeNotification", "NSInvalidArgumentException", "NSRangeException",
          "NSGenericException", "NSInternalInconsistencyException", "NSFilePosixPermissions", "NSCocoaErrorDomain",
          "NSPOSIXErrorDomain", "NSURLErrorDomain", "NSFileTypeDirectory", "NSFileTypeRegular",
          "NSFileTypeSymbolicLink"}) {
        constants()[std::string("_") + name] = constant_string(name);
    }
}

void ensure_defined() {
    static std::once_flag once;
    std::call_once(once, define_all);
}

}  // namespace

loader::HostLibrary make_foundation() {
    ensure_defined();
    loader::HostLibrary library{std::string(kFoundationInstallName)};
    const struct {
        const char* name;
        objc::Class cls;
    } classes[] = {
        {"NSString", g_classes.string},
        {"NSMutableString", g_classes.mutable_string},
        {"NSConstantString", g_classes.constant_string},
        {"NSNumber", g_classes.number},
        {"NSNull", g_classes.null},
        {"NSDate", g_classes.date},
        {"NSUUID", g_classes.uuid},
        {"NSData", g_classes.data},
        {"NSMutableData", g_classes.mutable_data},
        {"NSArray", g_classes.array},
        {"NSMutableArray", g_classes.mutable_array},
        {"NSDictionary", g_classes.dictionary},
        {"NSMutableDictionary", g_classes.mutable_dictionary},
        {"NSSet", g_classes.set},
        {"NSMutableSet", g_classes.mutable_set},
        {"NSException", g_classes.exception},
        {"NSLock", g_classes.lock},
        {"NSRecursiveLock", g_classes.recursive_lock},
        {"NSCondition", g_classes.condition},
        {"NSAutoreleasePool", g_classes.pool},
        {"NSThread", g_classes.thread},
        {"NSMethodSignature", g_classes.signature},
        {"NSInvocation", g_classes.invocation},
        {"NSNotification", g_classes.notification},
        {"NSNotificationCenter", g_classes.notification_center},
        {"NSProcessInfo", g_classes.process_info},
        {"NSBundle", g_classes.bundle},
        {"NSFileManager", g_classes.file_manager},
        {"NSInputStream", g_classes.input_stream},
    };
    for (const auto& [name, cls] : classes) {
        define(library, std::string("_OBJC_CLASS_$_") + name, cls);
        define(library, std::string("_OBJC_METACLASS_$_") + name, cls->isa);
    }
    for (const char* name :
         {"NSError",
          "NSCharacterSet",
          "NSJSONSerialization",
          "NSAssertionHandler",
          "NSLayoutConstraint",
          "NSURLRequest",
          "NSMutableURLRequest",
          "NSHTTPURLResponse",
          "NSURLSession",
          "NSURLSessionDataTask",
          "NSURLConnection",
          "NSHTTPCookie",
          "NSHTTPCookieStorage",
          "NSOperationQueue",
          "NSFileHandle",
          "NSTask",
          "NSPredicate",
          "NSDistributedNotificationCenter",
          "NSKeyedArchiver",
          "NSKeyedUnarchiver",
          "NSAppleEventManager",
          "NSBackgroundActivityScheduler",
          "NSDateFormatter",
          "NSURLComponents",
          "NSValue",
          "NSAttributedString",
          "NSMutableAttributedString",
          "NSUserNotification",
          "NSUserNotificationCenter"}) {
        objc::Class cls = objc::class_named(name);
        define(library, std::string("_OBJC_CLASS_$_") + name, cls);
        define(library, std::string("_OBJC_METACLASS_$_") + name, cls->isa);
    }
    for (auto& [name, value] : constants()) define(library, name, &value);
    define(library, "_NSLog", &ns_log);
    define(library, "_NSLogv", &ns_logv);
    define(library, "_NSStringFromClass", &ns_string_from_class);
    define(library, "_NSClassFromString", &ns_class_from_string);
    define(library, "_NSStringFromSelector", &ns_string_from_selector);
    define(library, "_NSSelectorFromString", &ns_selector_from_string);
    define(library, "_NSSearchPathForDirectoriesInDomains", &ns_search_paths);
    define(library, "_NSHomeDirectory", &ns_home_directory);
    define(library, "_NSTemporaryDirectory", &ns_temporary_directory);
    define(library, "_NSInsetRect", &ns_inset_rect);
    define(library, "_NSPointInRect", &ns_point_in_rect);
    define(library, "_NSMouseInRect", &ns_mouse_in_rect);
    define(library, "_NSIsEmptyRect", &ns_is_empty_rect);
    define(library, "_NSEqualRects", &ns_equal_rects);
    define(library, "_NSUnionRect", &ns_union_rect);
    define(library, "_NSFileTypeForHFSTypeCode", &ns_file_type_for_hfs_type_code);
    define(library, "_NSZeroRect", &g_zero_rect);
    define(library, "_NSZeroSize", &g_zero_size);
    define(library, "_NSZeroPoint", const_cast<double*>(g_zero_point));
    return library;
}

loader::HostLibrary string_constants(const char* framework, std::initializer_list<const char*> names,
                                     std::initializer_list<std::pair<const char*, const char*>> valued = {}) {
    ensure_defined();
    loader::HostLibrary library{
        std::string("/System/Library/Frameworks/") + framework + ".framework/Versions/A/" + framework};
    static std::deque<Id> slots;
    for (const char* name : names) {
        slots.push_back(fnd::constant_string(name));
        define(library, std::string("_") + name, &slots.back());
    }
    for (const auto& [name, value] : valued) {
        slots.push_back(fnd::constant_string(value));
        define(library, std::string("_") + name, &slots.back());
    }
    return library;
}

void export_classes(loader::HostLibrary& library, std::initializer_list<const char*> names) {
    for (const char* name : names) {
        objc::Class cls = objc::class_named(name);
        define(library, std::string("_OBJC_CLASS_$_") + name, cls);
        define(library, std::string("_OBJC_METACLASS_$_") + name, cls->isa);
    }
}

loader::HostLibrary make_avfoundation() {
    loader::HostLibrary library =
        string_constants("AVFoundation",
                         {"AVCaptureDeviceWasConnectedNotification", "AVCaptureDeviceWasDisconnectedNotification",
                          "AVCaptureSessionDidStartRunningNotification", "AVCaptureSessionDidStopRunningNotification",
                          "AVCaptureSessionErrorKey", "AVCaptureSessionRuntimeErrorNotification"},
                         {{"AVMediaTypeAudio", "soun"}, {"AVMediaTypeVideo", "vide"}});
    export_classes(library, {"AVCaptureDevice", "AVCaptureDeviceFormat", "AVFrameRateRange", "AVCaptureDeviceInput",
                             "AVCaptureSession", "AVCaptureVideoDataOutput"});
    return library;
}

loader::HostLibrary make_contacts() {
    loader::HostLibrary library =
        string_constants("Contacts", {"CNContactFamilyNameKey", "CNContactGivenNameKey", "CNContactPhoneNumbersKey"});
    export_classes(library, {"CNContactStore", "CNContactFetchRequest"});
    return library;
}

loader::HostLibrary make_coreml() {
    loader::HostLibrary library = string_constants("CoreML", {});
    export_classes(library,
                   {"MLModel", "MLModelConfiguration", "MLPredictionOptions", "MLMultiArray", "MLFeatureValue"});
    return library;
}

loader::HostLibrary make_usernotifications() {
    loader::HostLibrary library = string_constants(
        "UserNotifications", {},
        {{"UNNotificationDefaultActionIdentifier", "com.apple.UNNotificationDefaultActionIdentifier"},
         {"UNNotificationDismissActionIdentifier", "com.apple.UNNotificationDismissActionIdentifier"}});
    export_classes(library, {"UNUserNotificationCenter", "UNNotificationSettings", "UNNotificationContent",
                             "UNMutableNotificationContent", "UNNotificationRequest", "UNNotificationAttachment",
                             "UNNotificationAction", "UNNotificationCategory"});
    return library;
}

loader::HostLibrary make_corehaptics() {
    loader::HostLibrary library = string_constants(
        "CoreHaptics", {"CHHapticDynamicParameterIDHapticIntensityControl", "CHHapticEventParameterIDHapticIntensity",
                        "CHHapticEventTypeHapticContinuous"});
    export_classes(library, {"CHHapticDynamicParameter", "CHHapticEvent", "CHHapticEventParameter", "CHHapticPattern",
                             "CHHapticEngine"});
    return library;
}

loader::HostLibrary make_gamecontroller() {
    static float infinite = 1e38f;
    // clang-format off
    loader::HostLibrary library = string_constants("GameController", {
        "GCControllerDidConnectNotification",
        "GCControllerDidDisconnectNotification",
        "GCMouseDidConnectNotification",
        "GCMouseDidDisconnectNotification",
        "GCHapticsLocalityHandles",
        "GCHapticsLocalityLeftHandle",
        "GCHapticsLocalityLeftTrigger",
        "GCHapticsLocalityRightHandle",
        "GCHapticsLocalityRightTrigger",
        "GCHapticsLocalityTriggers",
    }, {
        {"GCInputButtonA", "Button A"},
        {"GCInputButtonB", "Button B"},
        {"GCInputButtonHome", "Button Home"},
        {"GCInputButtonMenu", "Button Menu"},
        {"GCInputButtonOptions", "Button Options"},
        {"GCInputButtonX", "Button X"},
        {"GCInputButtonY", "Button Y"},
        {"GCInputDirectionPad", "Direction Pad"},
        {"GCInputDualShockTouchpadButton", "DualShock Touchpad Button"},
        {"GCInputDualShockTouchpadOne", "DualShock Touchpad One"},
        {"GCInputDualShockTouchpadTwo", "DualShock Touchpad Two"},
        {"GCInputLeftShoulder", "Left Shoulder"},
        {"GCInputLeftThumbstick", "Left Thumbstick"},
        {"GCInputLeftThumbstickButton", "Left Thumbstick Button"},
        {"GCInputLeftTrigger", "Left Trigger"},
        {"GCInputRightShoulder", "Right Shoulder"},
        {"GCInputRightThumbstick", "Right Thumbstick"},
        {"GCInputRightThumbstickButton", "Right Thumbstick Button"},
        {"GCInputRightTrigger", "Right Trigger"},
        {"GCInputXboxPaddleOne", "Xbox Paddle One"},
        {"GCInputXboxPaddleTwo", "Xbox Paddle Two"},
        {"GCInputXboxPaddleThree", "Xbox Paddle Three"},
        {"GCInputXboxPaddleFour", "Xbox Paddle Four"},
    });
    define(library, "_GCHapticDurationInfinite", &infinite);
    for (const char* name :
         {"GCController", "GCExtendedGamepad", "GCControllerButtonInput", "GCControllerAxisInput",
          "GCControllerDirectionPad"}) {
        objc::Class cls = objc::class_named(name);
        define(library, std::string("_OBJC_CLASS_$_") + name, cls);
        define(library, std::string("_OBJC_METACLASS_$_") + name, cls->isa);
    }
    return library;
}

loader::HostLibrary make_cfnetwork() {
    return string_constants("CFNetwork",
                            {"kCFProxyHostNameKey", "kCFProxyPasswordKey", "kCFProxyPortNumberKey", "kCFProxyTypeFTP",
                             "kCFProxyTypeHTTP", "kCFProxyTypeHTTPS", "kCFProxyTypeKey", "kCFProxyTypeNone",
                             "kCFProxyTypeSOCKS", "kCFProxyUsernameKey"});
}

loader::HostLibrary make_imageio() {
    return string_constants("ImageIO", {},
                            {{"kCGImagePropertyPixelWidth", "PixelWidth"}, {"kCGImagePropertyPixelHeight", "PixelHeight"}});
}

// Only libfbxsdk imports libxml2, and its calls are unbound stubs, so xmlFree only ever sees null.
loader::HostLibrary make_libxml2() {
    static void (*xml_free)(void*) = &std::free;
    loader::HostLibrary library{"/usr/lib/libxml2.2.dylib"};
    define(library, "_xmlFree", &xml_free);
    return library;
}

loader::HostLibrary make_diskarbitration() {
    loader::HostLibrary library =
        string_constants("DiskArbitration", {}, {{"kDADiskDescriptionDeviceModelKey", "DADeviceModel"}});
    register_disk_arbitration(library);
    return library;
}

loader::HostLibrary make_gss() {
    // Apple's gssapi.h packs to 2 on x86_64, so elements sits at offset 4.
#pragma pack(push, 2)
    struct OidDesc {
        std::uint32_t length;
        const void* elements;
    };
#pragma pack(pop)
    static_assert(sizeof(OidDesc) == 12);
    // GSS_C_NT_HOSTBASED_SERVICE, 1.2.840.113554.1.2.1.4 (RFC 2744).
    static const unsigned char hostbased[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x12, 0x01, 0x02, 0x01, 0x04};
    static OidDesc hostbased_oid{sizeof hostbased, hostbased};
    loader::HostLibrary library = string_constants("GSS", {});
    define(library, "___gss_c_nt_hostbased_service_oid_desc", &hostbased_oid);
    return library;
}

void ensure_foundation_defined() { ensure_defined(); }

}  // namespace nightcap::darwin
