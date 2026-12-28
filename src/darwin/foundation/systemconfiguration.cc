// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/systemconfiguration.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <sstream>

#include "fnd.h"
#include "nightcap/darwin/dispatch.h"
#include "registry.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using fnd::Id;

constexpr std::uint32_t kReachable = 1U << 1;
constexpr std::uint32_t kIsLocalAddress = 1U << 16;
constexpr std::uint32_t kIsDirect = 1U << 17;
constexpr std::uint8_t kDarwinInet = 2;
constexpr std::uint8_t kDarwinInet6 = 30;

fnd::Class g_reachability, g_store, g_preferences;

struct Context {
    std::int64_t version;
    void* info;
    const void* (*retain)(const void*);
    void (*release)(const void*);
    const void* describe;
};

using Callout = void (*)(Id target, std::uint32_t flags, void* info);

struct ReachabilityState {
    std::uint8_t family = 0;
    bool zero = false;
    bool loopback = false;
    Callout callout = nullptr;
    void* info = nullptr;
    // Bumped when delivery stops or the callout changes; a queued report from before is dropped.
    std::atomic<std::uint64_t> generation{0};
};

ReachabilityState& reach(Id self) { return *fnd::state<ReachabilityState>(self); }

Id make_ref(fnd::Class cls, void* state) {
    Id self = fnd::make_instance(cls);
    fnd::state_slot(self) = state;
    return self;
}

template <typename T>
void dealloc_state(Id self, objc::Sel) {
    delete fnd::state<T>(self);
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

// The default route's interface from /proc/net/route, empty when offline.
std::string primary_interface() {
    std::ifstream route("/proc/net/route");
    std::string line;
    std::getline(route, line);
    while (std::getline(route, line)) {
        std::istringstream words(line);
        std::string name, destination, gateway;
        unsigned flags = 0;
        words >> name >> destination >> gateway >> std::hex >> flags;
        if (destination == "00000000" && (flags & 2U) != 0) return name;
    }
    return {};
}

Id reachability_create(void*, const std::uint8_t* address) {
    auto* state = new ReachabilityState;
    if (address != nullptr) {
        state->family = address[1];
        const std::uint8_t* bytes = state->family == kDarwinInet6 ? address + 8 : address + 4;
        const std::size_t size = state->family == kDarwinInet6 ? 16 : 4;
        state->zero = true;
        for (std::size_t i = 0; i < size; ++i) state->zero = state->zero && bytes[i] == 0;
        state->loopback = state->family == kDarwinInet
                              ? bytes[0] == 127
                              : (bytes[15] == 1 && std::all_of(bytes, bytes + 15, [](auto b) { return b == 0; }));
    }
    return make_ref(g_reachability, state);
}

// Reachability of the remote end, as Apple judges a pair; the local address only picks the interface.
Id reachability_create_pair(void* allocator, const std::uint8_t* local, const std::uint8_t* remote) {
    return reachability_create(allocator, remote != nullptr ? remote : local);
}

std::uint32_t flags_of(const ReachabilityState& state) {
    if (state.loopback) return kReachable | kIsLocalAddress | kIsDirect;
    return primary_interface().empty() ? 0 : kReachable;
}

bool reachability_flags(Id ref, std::uint32_t* flags) {
    if (flags == nullptr) return false;
    *flags = flags_of(reach(ref));
    return true;
}

void stop_reports(Id ref) { reach(ref).generation.fetch_add(1, std::memory_order_acq_rel); }

bool reachability_set_callback(Id ref, Callout callout, const Context* context) {
    stop_reports(ref);
    reach(ref).callout = callout;
    reach(ref).info = context != nullptr ? context->info : nullptr;
    return true;
}

struct Report {
    Id target;
    std::uint64_t generation;
};

// The current flags once on `queue`, unless delivery stopped since.
void report_on(const void* queue, Id ref) {
    auto* report = new Report{objc::retain(ref), reach(ref).generation.load(std::memory_order_acquire)};
    queue_async_f(queue, report, [](void* raw) {
        const auto* queued = static_cast<Report*>(raw);
        const ReachabilityState& state = reach(queued->target);
        if (state.callout != nullptr && state.generation.load(std::memory_order_acquire) == queued->generation) {
            state.callout(queued->target, flags_of(state), state.info);
        }
        objc::release(queued->target);
        delete queued;
    });
}

// Apple reports the current flags once on scheduling; later changes are not watched.
bool reachability_schedule(Id ref, Id, Id) {
    if (reach(ref).callout != nullptr) report_on(main_queue_object(), ref);
    return true;
}
bool reachability_unschedule(Id ref, Id, Id) {
    stop_reports(ref);
    return true;
}

// Like scheduling: the current flags once on the queue; a null queue stops delivery.
bool reachability_set_queue(Id ref, Id queue) {
    if (queue == nullptr) {
        stop_reports(ref);
        return true;
    }
    if (reach(ref).callout != nullptr) report_on(queue, ref);
    return true;
}

struct StoreState {};

Id store_create(void*, Id, void*, const Context*) { return make_ref(g_store, new StoreState); }
Id store_create_with_options(void*, Id, Id, void*, const Context*) { return make_ref(g_store, new StoreState); }

// "Create": the caller owns the key and releases it, so it must not also sit in a pool.
Id store_key(void*, Id domain, Id entity) {
    return fnd::new_string_utf8(fnd::utf8_of(domain) + "/Network/Global/" + fnd::utf8_of(entity));
}

Id store_copy_value(Id, Id key) {
    if (key == nullptr || fnd::utf8_of(key) != "State:/Network/Global/IPv4") return nullptr;
    const std::string name = primary_interface();
    if (name.empty()) return nullptr;
    return objc::retain(fnd::dictionary_from({{fnd::constant_string("PrimaryInterface"), fnd::string_utf8(name)}}));
}

Id store_copy_proxies(Id) { return objc::retain(fnd::dictionary_from({})); }

struct PreferencesState {};

Id preferences_create(void*, Id, Id) { return make_ref(g_preferences, new PreferencesState); }
Id preferences_value(Id, Id) { return nullptr; }
Id service_copy(Id, Id) { return nullptr; }
Id service_interface(Id) { return nullptr; }
Id interface_type(Id) { return nullptr; }

}  // namespace

loader::HostLibrary make_systemconfiguration() {
    ensure_foundation_defined();
    static std::once_flag once;
    std::call_once(once, [] {
        auto& root = objc::g_nsobject_class;
        g_reachability = fnd::Builder("SCNetworkReachability", &root)
                             .ivar("_impl")
                             .method("dealloc", dealloc_state<ReachabilityState>)
                             .finish();
        g_store =
            fnd::Builder("SCDynamicStore", &root).ivar("_impl").method("dealloc", dealloc_state<StoreState>).finish();
        g_preferences = fnd::Builder("SCPreferences", &root)
                            .ivar("_impl")
                            .method("dealloc", dealloc_state<PreferencesState>)
                            .finish();
    });
    loader::HostLibrary library{std::string(kSystemConfigurationInstallName)};
    define(library, "_SCNetworkReachabilityCreateWithAddress", &reachability_create);
    define(library, "_SCNetworkReachabilityCreateWithAddressPair", &reachability_create_pair);
    define(library, "_SCNetworkReachabilitySetDispatchQueue", &reachability_set_queue);
    define(library, "_SCNetworkReachabilityGetFlags", &reachability_flags);
    define(library, "_SCNetworkReachabilitySetCallback", &reachability_set_callback);
    define(library, "_SCNetworkReachabilityScheduleWithRunLoop", &reachability_schedule);
    define(library, "_SCNetworkReachabilityUnscheduleFromRunLoop", &reachability_unschedule);
    define(library, "_SCDynamicStoreCreate", &store_create);
    define(library, "_SCDynamicStoreCreateWithOptions", &store_create_with_options);
    define(library, "_SCDynamicStoreKeyCreateNetworkGlobalEntity", &store_key);
    define(library, "_SCDynamicStoreCopyValue", &store_copy_value);
    define(library, "_SCDynamicStoreCopyProxies", &store_copy_proxies);
    define(library, "_SCPreferencesCreate", &preferences_create);
    define(library, "_SCPreferencesGetValue", &preferences_value);
    define(library, "_SCNetworkServiceCopy", &service_copy);
    define(library, "_SCNetworkServiceGetInterface", &service_interface);
    define(library, "_SCNetworkInterfaceGetInterfaceType", &interface_type);
    static std::deque<Id> constants;
    for (const auto& [symbol, text] : std::initializer_list<std::pair<const char*, const char*>>{
             {"_kSCDynamicStoreDomainState", "State:"},
             {"_kSCDynamicStoreUseSessionKeys", "UseSessionKeys"},
             {"_kSCDynamicStorePropNetPrimaryInterface", "PrimaryInterface"},
             {"_kSCEntNetIPv4", "IPv4"},
             {"_kSCEntNetInterface", "Interface"},
             {"_kSCNetworkInterfaceTypeEthernet", "Ethernet"},
             {"_kSCNetworkInterfaceTypeIEEE80211", "IEEE80211"},
             {"_kSCPrefNetworkServices", "NetworkServices"},
             {"_kSCPropNetInterfaceDeviceName", "DeviceName"},
             {"_kSCPropNetProxiesExceptionsList", "ExceptionsList"},
             {"_kSCPropNetProxiesExcludeSimpleHostnames", "ExcludeSimpleHostnames"},
             {"_kSCPropNetProxiesFTPEnable", "FTPEnable"},
             {"_kSCPropNetProxiesFTPPort", "FTPPort"},
             {"_kSCPropNetProxiesFTPProxy", "FTPProxy"},
             {"_kSCPropNetProxiesHTTPEnable", "HTTPEnable"},
             {"_kSCPropNetProxiesHTTPPort", "HTTPPort"},
             {"_kSCPropNetProxiesHTTPProxy", "HTTPProxy"},
             {"_kSCPropNetProxiesHTTPSEnable", "HTTPSEnable"},
             {"_kSCPropNetProxiesHTTPSPort", "HTTPSPort"},
             {"_kSCPropNetProxiesHTTPSProxy", "HTTPSProxy"},
             {"_kSCPropNetProxiesProxyAutoConfigEnable", "ProxyAutoConfigEnable"},
             {"_kSCPropNetProxiesProxyAutoConfigURLString", "ProxyAutoConfigURLString"},
             {"_kSCPropNetProxiesSOCKSEnable", "SOCKSEnable"},
             {"_kSCPropNetProxiesSOCKSPort", "SOCKSPort"},
             {"_kSCPropNetProxiesSOCKSProxy", "SOCKSProxy"}}) {
        constants.push_back(fnd::constant_string(text));
        define(library, symbol, &constants.back());
    }
    return library;
}

}  // namespace nightcap::darwin
