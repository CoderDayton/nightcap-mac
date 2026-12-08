// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/iokit.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>

#include "foundation/fnd.h"
#include "libsystem/identity.h"
#include "nightcap/darwin/systemconfiguration.h"
#include "registry.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using fnd::Id;

constexpr std::uint32_t kBadArgument = 0xe00002c2;
constexpr std::uint32_t kNotFound = 0xe00002f0;

fnd::Class g_object;
std::uint32_t g_master_port = 0;

Id new_object() { return objc::retain(fnd::make_instance(g_object)); }

constexpr std::uint32_t kPlatformExpert = 1;
constexpr std::uint64_t kPlatformExpertId = 0x100000100;

Id service_matching(const char* name) {
    return objc::retain(fnd::dictionary_from(
        {{fnd::constant_string("IOProviderClass"), fnd::string_utf8(name != nullptr ? name : "")}}));
}
Id entry_id_matching(std::uint64_t) { return objc::retain(fnd::dictionary_from({})); }

// Takes the caller's reference to matching, as IOKit does.
std::uint32_t matching_service(std::uint32_t, Id matching) {
    if (matching == nullptr) return 0;
    Id provider = fnd::msg(matching, "objectForKey:", fnd::constant_string("IOProviderClass"));
    const bool platform = provider != nullptr && fnd::utf8_of(provider) == "IOPlatformExpertDevice";
    objc::release(matching);
    return platform ? kPlatformExpert : 0;
}
std::uint32_t matching_services(std::uint32_t, Id, std::uint32_t* iterator) {
    if (iterator != nullptr) *iterator = 0;
    return 0;
}
std::uint32_t add_notification(void*, const char*, Id, void*, void*, std::uint32_t* iterator) {
    if (iterator != nullptr) *iterator = 0;
    return 0;
}
std::uint32_t iterator_next(std::uint32_t) { return 0; }
bool iterator_valid(std::uint32_t) { return false; }
std::uint32_t object_release(std::uint32_t) { return 0; }
std::uint32_t object_retain(std::uint32_t) { return 0; }
bool object_equal(std::uint32_t a, std::uint32_t b) { return a == b; }
void* notification_port_create(std::uint32_t) { return new_object(); }
void notification_port_destroy(Id port) { objc::release(port); }
std::uint32_t notification_port_mach_port(void*) { return 0; }
void dispatch_callout(void*) {}
std::uint32_t registry_from_path(std::uint32_t, const char* path) {
    if (path == nullptr) return 0;
    const std::string_view text = path;
    return text == "IOService:/" || text == "IODeviceTree:/" ? kPlatformExpert : 0;
}

Id c_string_data(const char* text) { return fnd::data_from(text, std::strlen(text) + 1); }

std::vector<std::pair<Id, Id>> platform_properties() {
    std::vector<std::pair<Id, Id>> out = {
        {fnd::string_utf8("model"), c_string_data(identity::kModel)},
        {fnd::string_utf8("manufacturer"), c_string_data("Apple Inc.")},
    };
    if (const auto uuid = identity::host_uuid_string())
        out.emplace_back(fnd::string_utf8("IOPlatformUUID"), fnd::string_utf8(*uuid));
    if (const auto serial = identity::host_serial())
        out.emplace_back(fnd::string_utf8("IOPlatformSerialNumber"), fnd::string_utf8(*serial));
    return out;
}

std::atomic<std::uint64_t> g_video_memory{0};

std::optional<std::vector<std::pair<Id, Id>>> entry_properties(std::uint32_t entry) {
    if (entry == kPlatformExpert) return platform_properties();
    if (entry != kDisplayService) return std::nullopt;
    std::vector<std::pair<Id, Id>> out;
    if (const std::uint64_t bytes = g_video_memory.load()) {
        out.emplace_back(fnd::string_utf8("IOFBMemorySize"), fnd::number_integer(static_cast<std::int64_t>(bytes)));
    }
    return out;
}

Id registry_property(std::uint32_t entry, Id key, void*, std::uint32_t) {
    const auto properties = entry_properties(entry);
    if (!properties || key == nullptr) return nullptr;
    const std::string name = fnd::utf8_of(key);
    for (const auto& [property, value] : *properties) {
        if (fnd::utf8_of(property) == name) return objc::retain(value);
    }
    return nullptr;
}
std::uint32_t registry_properties(std::uint32_t entry, Id* out, void*, std::uint32_t) {
    if (out == nullptr) return kBadArgument;
    const auto properties = entry_properties(entry);
    *out = properties ? objc::retain(fnd::dictionary_from(*properties)) : nullptr;
    return *out != nullptr ? 0 : kBadArgument;
}
std::uint32_t registry_parent(std::uint32_t, const char*, std::uint32_t*) { return kNotFound; }
std::uint32_t registry_entry_id(std::uint32_t entry, std::uint64_t* id) {
    if (entry != kPlatformExpert || id == nullptr) return kBadArgument;
    *id = kPlatformExpertId;
    return 0;
}

// No HID devices exist, so the manager reports an empty set and never calls back.
Id hid_manager_create(void*, std::uint32_t) { return new_object(); }
std::uint32_t hid_manager_status(Id) { return 0; }
void hid_manager_void(Id, ...) {}
Id hid_manager_devices(Id) { return objc::retain(fnd::cmsg(fnd::g_classes.set, "new")); }

Id hid_null(Id, ...) { return nullptr; }
std::uint32_t hid_error(Id, ...) { return kBadArgument; }
std::int64_t hid_zero(Id, ...) { return 0; }
std::uint64_t hid_element_type_id() { return 0x7101; }

// Power sources come from /sys/class/power_supply.
std::string read_text(const std::filesystem::path& path) {
    std::ifstream file(path);
    std::string text;
    std::getline(file, text);
    return text;
}

Id power_info(void) {
    std::vector<std::pair<Id, Id>> entries;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/sys/class/power_supply", ec)) {
        if (read_text(entry.path() / "type") != "Battery") continue;
        const std::string name = entry.path().filename().string();
        const std::string status = read_text(entry.path() / "status");
        const int capacity = std::atoi(read_text(entry.path() / "capacity").c_str());
        Id description = fnd::dictionary_from(
            {{fnd::string_utf8("Name"), fnd::string_utf8(name)},
             {fnd::string_utf8("Type"), fnd::string_utf8("InternalBattery")},
             {fnd::string_utf8("Current Capacity"), fnd::number_integer(capacity)},
             {fnd::string_utf8("Max Capacity"), fnd::number_integer(100)},
             {fnd::string_utf8("Is Charging"), fnd::number_bool(status == "Charging")},
             {fnd::string_utf8("Power Source State"),
              fnd::string_utf8(status == "Discharging" ? "Battery Power" : "AC Power")}});
        entries.emplace_back(fnd::string_utf8(name), description);
    }
    return objc::retain(fnd::dictionary_from(entries));
}
Id power_list(Id info) { return objc::retain(fnd::msg(info, "allKeys")); }
Id power_description(Id info, Id source) { return fnd::msg(info, "objectForKey:", source); }

alignas(8) unsigned char g_empty_source_context[128];
Id power_source(void*, void*) { return fnd::runloop_source_create(0, g_empty_source_context); }

}  // namespace

void set_video_memory_size(std::uint64_t bytes) { g_video_memory.store(bytes); }

loader::HostLibrary make_iokit() {
    ensure_foundation_defined();
    static std::once_flag once;
    std::call_once(once, [] { g_object = fnd::Builder("IOKitObject", &objc::g_nsobject_class).finish(); });
    loader::HostLibrary library{std::string(kIOKitInstallName)};
    define(library, "_kIOMasterPortDefault", &g_master_port);
    define(library, "_IOServiceMatching", &service_matching);
    define(library, "_IORegistryEntryIDMatching", &entry_id_matching);
    define(library, "_IOServiceGetMatchingService", &matching_service);
    define(library, "_IOServiceGetMatchingServices", &matching_services);
    define(library, "_IOServiceAddMatchingNotification", &add_notification);
    define(library, "_IOIteratorNext", &iterator_next);
    define(library, "_IOIteratorIsValid", &iterator_valid);
    define(library, "_IOObjectRelease", &object_release);
    define(library, "_IOObjectRetain", &object_retain);
    define(library, "_IOObjectIsEqualTo", &object_equal);
    define(library, "_IONotificationPortCreate", &notification_port_create);
    define(library, "_IONotificationPortDestroy", &notification_port_destroy);
    define(library, "_IONotificationPortGetMachPort", &notification_port_mach_port);
    define(library, "_IODispatchCalloutFromMessage", &dispatch_callout);
    define(library, "_IORegistryEntryFromPath", &registry_from_path);
    define(library, "_IORegistryEntryCreateCFProperty", &registry_property);
    define(library, "_IORegistryEntryCreateCFProperties", &registry_properties);
    define(library, "_IORegistryEntryGetParentEntry", &registry_parent);
    define(library, "_IORegistryEntryGetRegistryEntryID", &registry_entry_id);
    define(library, "_IOHIDManagerCreate", &hid_manager_create);
    for (const char* name : {"Open", "Close"})
        define(library, std::string("_IOHIDManager") + name, &hid_manager_status);
    for (const char* name :
         {"SetDeviceMatching", "SetDeviceMatchingMultiple", "RegisterDeviceMatchingCallback",
          "RegisterDeviceRemovalCallback", "RegisterInputValueCallback", "ScheduleWithRunLoop",
          "UnscheduleFromRunLoop"}) {
        define(library, std::string("_IOHIDManager") + name, &hid_manager_void);
    }
    define(library, "_IOHIDManagerCopyDevices", &hid_manager_devices);
    for (const char* name : {"CopyMatchingElements", "Create", "GetProperty"})
        define(library, std::string("_IOHIDDevice") + name, &hid_null);
    for (const char* name : {"GetReport", "SetReport", "GetValue", "Open"})
        define(library, std::string("_IOHIDDevice") + name, &hid_error);
    for (const char* name :
         {"Close", "GetService", "RegisterInputReportCallback", "RegisterRemovalCallback", "ScheduleWithRunLoop",
          "UnscheduleFromRunLoop"}) {
        define(library, std::string("_IOHIDDevice") + name, &hid_zero);
    }
    for (const char* name : {"GetChildren", "GetDevice"})
        define(library, std::string("_IOHIDElement") + name, &hid_null);
    for (const char* name : {"GetCookie", "GetLogicalMax", "GetLogicalMin", "GetType", "GetUsage", "GetUsagePage"}) {
        define(library, std::string("_IOHIDElement") + name, &hid_zero);
    }
    define(library, "_IOHIDElementGetTypeID", &hid_element_type_id);
    define(library, "_IOHIDValueGetElement", &hid_null);
    define(library, "_IOHIDValueGetIntegerValue", &hid_zero);
    define(library, "_IOPSCopyPowerSourcesInfo", &power_info);
    define(library, "_IOPSCopyPowerSourcesList", &power_list);
    define(library, "_IOPSGetPowerSourceDescription", &power_description);
    define(library, "_IOPSNotificationCreateRunLoopSource", &power_source);
    const loader::HostLibrary configuration = make_systemconfiguration();
    for (const char* name :
         {"_SCDynamicStoreCreate", "_SCDynamicStoreCopyValue", "_SCPreferencesCreate", "_SCPreferencesGetValue"}) {
        library.define(name, reinterpret_cast<const void*>(*configuration.find(name)));
    }
    return library;
}

}  // namespace nightcap::darwin
