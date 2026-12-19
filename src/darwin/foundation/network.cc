// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Network.framework's path monitor: one report of the host's interfaces when
// started. nw objects are Objective-C objects, so ARC retains them as usual.

#include <ifaddrs.h>
#include <net/if.h>
#include <sys/socket.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "fnd.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/systemconfiguration.h"
#include "registry.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using fnd::Id;

// nw_path_status_t and nw_interface_type_t.
constexpr int kSatisfied = 1, kUnsatisfied = 2;
constexpr int kOther = 0, kWifi = 1, kCellular = 2, kWired = 3;

fnd::Class g_monitor, g_path, g_interface;

struct Interface {
    std::string name;
    int type = kOther;
};
struct PathState {
    std::vector<Interface> interfaces;
};
struct InterfaceState {
    Interface interface;
};
struct MonitorState {
    const void* queue = nullptr;         // retained
    void* handler = nullptr;             // copied block
    std::atomic<bool> cancelled{false};  // read on the monitor's queue
};

template <typename T>
Id make_ref(fnd::Class cls, T* state) {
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

void monitor_dealloc(Id self, objc::Sel sel) {
    MonitorState* m = fnd::state<MonitorState>(self);
    if (m->queue != nullptr) release_object(m->queue);
    block_release(m->handler);
    dealloc_state<MonitorState>(self, sel);
}

int type_of(const std::string& name) {
    if (std::filesystem::exists("/sys/class/net/" + name + "/wireless")) return kWifi;
    if (name.starts_with("ww")) return kCellular;
    if (name.starts_with("tun") || name.starts_with("tap") || name.starts_with("wg")) return kOther;
    return kWired;
}

std::vector<Interface> host_interfaces() {
    std::vector<Interface> out;
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return out;
    for (ifaddrs* a = list; a != nullptr; a = a->ifa_next) {
        if (a->ifa_addr == nullptr || (a->ifa_flags & IFF_LOOPBACK) != 0) continue;
        if ((a->ifa_flags & IFF_UP) == 0 || (a->ifa_flags & IFF_RUNNING) == 0) continue;
        if (a->ifa_addr->sa_family != AF_INET && a->ifa_addr->sa_family != AF_INET6) continue;
        const std::string name = a->ifa_name;
        bool seen = false;
        for (const Interface& i : out) seen = seen || i.name == name;
        if (!seen) out.push_back({name, type_of(name)});
    }
    freeifaddrs(list);
    return out;
}

Id monitor_create() { return make_ref(g_monitor, new MonitorState); }

void monitor_set_queue(Id monitor, const void* queue) {
    MonitorState& m = *fnd::state<MonitorState>(monitor);
    if (queue != nullptr) retain_object(queue);
    if (m.queue != nullptr) release_object(m.queue);
    m.queue = queue;
}

void monitor_set_update_handler(Id monitor, const void* handler) {
    MonitorState& m = *fnd::state<MonitorState>(monitor);
    void* copy = block_copy(handler);
    block_release(m.handler);
    m.handler = copy;
}

void monitor_start(Id monitor) {
    MonitorState& m = *fnd::state<MonitorState>(monitor);
    if (m.queue == nullptr || m.handler == nullptr || m.cancelled) return;
    objc::retain(monitor);
    queue_async_f(m.queue, monitor, [](void* raw) {
        Id self = static_cast<Id>(raw);
        const MonitorState& state = *fnd::state<MonitorState>(self);
        if (!state.cancelled && state.handler != nullptr) {
            Id path = make_ref(g_path, new PathState{host_interfaces()});
            fnd::call_block<void, Id>(state.handler, path);
            objc::release(path);
        }
        objc::release(self);
    });
}

void monitor_cancel(Id monitor) { fnd::state<MonitorState>(monitor)->cancelled = true; }

int path_status(Id path) {
    return path != nullptr && !fnd::state<PathState>(path)->interfaces.empty() ? kSatisfied : kUnsatisfied;
}
bool path_is_expensive(Id path) {
    if (path == nullptr) return false;
    for (const Interface& i : fnd::state<PathState>(path)->interfaces) {
        if (i.type == kCellular) return true;
    }
    return false;
}
bool path_is_constrained(Id) { return false; }

void path_enumerate_interfaces(Id path, const void* block) {
    if (path == nullptr || block == nullptr) return;
    for (const Interface& i : fnd::state<PathState>(path)->interfaces) {
        Id interface = make_ref(g_interface, new InterfaceState{i});
        const bool more = fnd::call_block<bool, Id>(block, interface);
        objc::release(interface);
        if (!more) break;
    }
}

const char* interface_name(Id interface) {
    return interface != nullptr ? fnd::state<InterfaceState>(interface)->interface.name.c_str() : nullptr;
}
int interface_type(Id interface) {
    return interface != nullptr ? fnd::state<InterfaceState>(interface)->interface.type : kOther;
}

}  // namespace

loader::HostLibrary make_network() {
    ensure_foundation_defined();
    static std::once_flag once;
    std::call_once(once, [] {
        auto& root = objc::g_nsobject_class;
        g_monitor = fnd::Builder("OS_nw_path_monitor", &root).ivar("_impl").method("dealloc", monitor_dealloc).finish();
        g_path = fnd::Builder("OS_nw_path", &root).ivar("_impl").method("dealloc", dealloc_state<PathState>).finish();
        g_interface = fnd::Builder("OS_nw_interface", &root)
                          .ivar("_impl")
                          .method("dealloc", dealloc_state<InterfaceState>)
                          .finish();
    });
    loader::HostLibrary library{std::string(kNetworkInstallName)};
    define(library, "_nw_path_monitor_create", &monitor_create);
    define(library, "_nw_path_monitor_set_queue", &monitor_set_queue);
    define(library, "_nw_path_monitor_set_update_handler", &monitor_set_update_handler);
    define(library, "_nw_path_monitor_start", &monitor_start);
    define(library, "_nw_path_monitor_cancel", &monitor_cancel);
    define(library, "_nw_path_get_status", &path_status);
    define(library, "_nw_path_is_expensive", &path_is_expensive);
    define(library, "_nw_path_is_constrained", &path_is_constrained);
    define(library, "_nw_path_enumerate_interfaces", &path_enumerate_interfaces);
    define(library, "_nw_interface_get_name", &interface_name);
    define(library, "_nw_interface_get_type", &interface_type);
    return library;
}

}  // namespace nightcap::darwin
