// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Bootstrap, MIG reply ports and NDR_record. The session's hub is launchd
// (ipc_link.h): a name checked in by one of its processes is seen by all.

#include <cstring>
#include <string>

#include "generated/abi.h"
#include "ipc_link.h"
#include "ipc_port.h"
#include "registry.h"

namespace nightcap::darwin::ipc {
namespace {

// From liblaunch's <servers/bootstrap.h>, which the fetched sources lack.
constexpr Return kBootstrapNotPrivileged = 1100;
constexpr Return kBootstrapNameInUse = 1101;
constexpr Return kBootstrapBadCount = 1104;
constexpr Return kBootstrapNoMemory = 1105;
constexpr std::size_t kNameMax = 128;  // sizeof(name_t)

Name bootstrap_port = 0;
const unsigned char ndr_record[8] = {0, 0, 0, 0, 1, 0, 0, 0};

Return lookup_args(Name port, const char* name, const Name* out) {
    if (port != bootstrap_port || port == 0) return abi::DARWIN_MACH_SEND_INVALID_DEST;
    if (name == nullptr || out == nullptr) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (strnlen(name, kNameMax) == kNameMax) return kBootstrapBadCount;
    return abi::DARWIN_KERN_SUCCESS;
}

Return darwin_bootstrap_check_in(Name port, const char* name, Name* out) {
    if (const Return error = lookup_args(port, name, out); error != 0) return error;
    Name receive;
    std::uint64_t id;
    {
        Lock lock(space().mutex);
        const std::shared_ptr<Port> service = new_port();
        ++service->srights;  // launchd's send right
        receive = give({RightType::kReceive, service, 0});
        if (receive == 0) return kBootstrapNoMemory;
        id = export_port(service);
    }
    const link::Reply reply = link::check_in(name, id);
    if (reply.code != 0) {
        Lock lock(space().mutex);
        mod_refs(receive, abi::DARWIN_MACH_PORT_RIGHT_RECEIVE, -1);
        return reply.code;
    }
    *out = receive;
    return abi::DARWIN_KERN_SUCCESS;
}

Return darwin_bootstrap_look_up(Name port, const char* name, Name* out) {
    if (const Return error = lookup_args(port, name, out); error != 0) return error;
    const link::Reply reply = link::look_up(name);
    if (reply.code != 0) return reply.code;
    Lock lock(space().mutex);
    const std::shared_ptr<Port> service = import_port(reply.id);
    if (service->dead) return kBootstrapUnknownService;
    ++service->srights;
    // The hub counted this process as a holder at the service's home.
    if (service->remote && std::exchange(service->counted, true)) link::release_home(reply.id, 1);
    *out = give({RightType::kSend, service, 0});
    return abi::DARWIN_KERN_SUCCESS;
}

const char* darwin_bootstrap_strerror(Return error) {
    switch (error) {
    case abi::DARWIN_KERN_SUCCESS: return "Success";
    case kBootstrapNotPrivileged: return "Permission denied";
    case kBootstrapNameInUse:
    case kBootstrapServiceActive: return "Service is active";
    case kBootstrapUnknownService: return "Unknown service name";
    case kBootstrapBadCount: return "Too many lookups were requested in one request";
    case kBootstrapNoMemory: return "Out of memory";
    default: return mach::error_string(error);
    }
}

// The thread's MIG reply port, made on first use and destroyed with the thread.
struct ReplyPort {
    Name name = 0;
    ~ReplyPort() { drop(); }
    void drop() {
        if (name == 0) return;
        Lock lock(space().mutex);
        mod_refs(name, abi::DARWIN_MACH_PORT_RIGHT_RECEIVE, -1);
        name = 0;
    }
};
thread_local ReplyPort reply_port;

Name darwin_mig_get_reply_port() {
    if (reply_port.name == 0) {
        Lock lock(space().mutex);
        reply_port.name = give({RightType::kReceive, new_port(), 0});
    }
    return reply_port.name;
}

void darwin_mig_put_reply_port(Name) {}

void darwin_mig_dealloc_reply_port(Name name) {
    if (name == reply_port.name) {
        reply_port.drop();
    } else if (name != 0) {
        Lock lock(space().mutex);
        mod_refs(name, abi::DARWIN_MACH_PORT_RIGHT_RECEIVE, -1);
    }
}

// launchd's receive right lives outside the space for good.
Name make_bootstrap_port() {
    Lock lock(space().mutex);
    static auto* launchd = new std::shared_ptr<Port>(new_port());
    (*launchd)->served = true;
    ++(*launchd)->srights;
    return give({RightType::kSend, *launchd, 0});
}

}  // namespace
}  // namespace nightcap::darwin::ipc

namespace nightcap::darwin {

void register_ipc(loader::HostLibrary& library) {
    using namespace ipc;
    if (bootstrap_port == 0) bootstrap_port = make_bootstrap_port();
    register_rights(library);
    register_messages(library);
    register_exceptions(library);
    register_thread_state(library);
    define(library, "_bootstrap_port", &bootstrap_port);
    define(library, "_NDR_record", &ndr_record);
    define(library, "_bootstrap_check_in", &darwin_bootstrap_check_in);
    define(library, "_bootstrap_look_up", &darwin_bootstrap_look_up);
    define(library, "_bootstrap_strerror", &darwin_bootstrap_strerror);
    define(library, "_mig_get_reply_port", &darwin_mig_get_reply_port);
    define(library, "_mig_put_reply_port", &darwin_mig_put_reply_port);
    define(library, "_mig_dealloc_reply_port", &darwin_mig_dealloc_reply_port);
}

}  // namespace nightcap::darwin
