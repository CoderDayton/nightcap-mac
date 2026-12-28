// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CFSocket over a native descriptor. One epoll thread watches every socket
// whose run loop source is scheduled and signals that source; the callouts
// run on the loop's own thread, as on macOS.

#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "fnd.h"
#include "libsystem/errno.h"
#include "libsystem/sockaddr.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

using namespace fnd;
using CFIndex = long;

enum CallBack : std::uint64_t {
    kRead = 1,
    kAccept = 2,
    kData = 3,
    kConnect = 4,
    kWrite = 8,
};
// The low two bits name one of read, accept and data.
constexpr std::uint64_t kReadKinds = 3;
constexpr std::uint64_t kReenableWrite = 8;
constexpr std::uint64_t kCloseOnInvalidate = 128;
constexpr std::uint64_t kDefaultFlags = kReadKinds | kCloseOnInvalidate;

struct Context {
    CFIndex version;
    void* info;
    const void* (*retain)(const void*);
    void (*release)(const void*);
    void* describe;
};
using Callout = void (*)(Id socket, std::uint64_t type, Id address, const void* data, void* info);

struct SocketState {
    int fd = -1;
    std::uint64_t types = 0;
    Callout callout = nullptr;
    Context context{};
    std::mutex mutex;
    std::uint64_t enabled = 0;  // guarded by mutex, as are the fields below
    std::uint64_t flags = kDefaultFlags;
    Id source = nullptr;  // retained
    Id loop = nullptr;
    std::vector<std::string> modes;  // the loop's modes the source is scheduled in
    bool watched = false;            // in the epoll set, holding the watcher's reference
    std::uint32_t armed = 0;         // events the oneshot watch is waiting for
    std::atomic<bool> valid{true};
    std::atomic<std::uint32_t> pending{0};
};

SocketState& socket_of(Id self) { return *state<SocketState>(self); }

std::uint32_t wanted_events(const SocketState& s) {
    std::uint32_t events = 0;
    if ((s.enabled & kReadKinds) != 0) events |= EPOLLIN;
    if ((s.enabled & (kWrite | kConnect)) != 0) events |= EPOLLOUT;
    return events;
}

// Whichever of the watcher and invalidate takes a socket out of the epoll set
// releases the watcher's reference; invalidate hands that release to the
// watcher thread, so an event it already took never sees a freed socket.
class Watcher {
public:
    // The caller holds s.mutex.
    void arm(Id socket, SocketState& s) {
        // epoll reports HUP and ERR even when nothing is asked; arming for nothing would repeat them forever.
        const std::uint32_t wanted = wanted_events(s);
        if (wanted == 0 && s.armed == 0) return;
        std::call_once(started_, [this] { start(); });
        s.armed = wanted;
        epoll_event event{};
        event.events = wanted | EPOLLONESHOT;
        event.data.ptr = socket;
        if (s.watched) {
            ::epoll_ctl(epoll_, EPOLL_CTL_MOD, s.fd, &event);
        } else if (::epoll_ctl(epoll_, EPOLL_CTL_ADD, s.fd, &event) == 0) {
            s.watched = true;
            objc::retain(socket);
        }
    }
    // The caller holds s.mutex; true when the watcher's reference must be retired.
    bool forget(SocketState& s) {
        if (!s.watched) return false;
        ::epoll_ctl(epoll_, EPOLL_CTL_DEL, s.fd, nullptr);
        s.watched = false;
        s.armed = 0;
        return true;
    }
    void retire(Id socket) {
        {
            const std::lock_guard lock(mutex_);
            retired_.push_back(socket);
        }
        const std::uint64_t one = 1;
        [[maybe_unused]] const ssize_t written = ::write(wake_, &one, sizeof one);
    }

private:
    void start() {
        epoll_ = ::epoll_create1(EPOLL_CLOEXEC);
        wake_ = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        epoll_event event{};
        event.events = EPOLLIN;
        event.data.ptr = nullptr;
        if (epoll_ < 0 || wake_ < 0 || ::epoll_ctl(epoll_, EPOLL_CTL_ADD, wake_, &event) != 0)
            raise("NSInternalInconsistencyException", "CFSocket cannot start its watcher");
        std::thread([this] { run(); }).detach();
    }

    void run() {
        epoll_event events[32];
        for (;;) {
            const int count = ::epoll_wait(epoll_, events, static_cast<int>(std::size(events)), -1);
            for (int i = 0; i < count; ++i) {
                if (events[i].data.ptr == nullptr) {
                    std::uint64_t drained = 0;
                    [[maybe_unused]] const ssize_t got = ::read(wake_, &drained, sizeof drained);
                    continue;
                }
                Id socket = static_cast<Id>(events[i].data.ptr);
                SocketState& s = socket_of(socket);
                Id source = nullptr, loop = nullptr;
                {
                    const std::lock_guard lock(s.mutex);
                    if (!s.watched) continue;
                    s.armed = 0;
                    s.pending.fetch_or(events[i].events, std::memory_order_acq_rel);
                    // Held past the lock: the socket can be invalidated meanwhile.
                    if (s.source != nullptr && s.loop != nullptr) {
                        source = objc::retain(s.source);
                        loop = objc::retain(s.loop);
                    }
                }
                if (source != nullptr) {
                    runloop_signal_source(source);
                    runloop_wake(loop);
                    objc::release(source);
                    objc::release(loop);
                }
            }
            std::vector<Id> retired;
            {
                const std::lock_guard lock(mutex_);
                retired.swap(retired_);
            }
            for (Id socket : retired) objc::release(socket);
        }
    }

    std::once_flag started_;
    int epoll_ = -1;
    int wake_ = -1;
    std::mutex mutex_;
    std::vector<Id> retired_;
};

Watcher& watcher() {
    static Watcher* const instance = new Watcher;
    return *instance;
}

Class g_socket_class;

void socket_dealloc(Id self, Sel) {
    if (auto* s = state<SocketState>(self)) {
        if (s->valid.load() && (s->flags & kCloseOnInvalidate) != 0) ::close(s->fd);
        if (s->valid.load() && s->context.release != nullptr) s->context.release(s->context.info);
        delete s;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

Id socket_create_with_native(void*, int fd, std::uint64_t types, Callout callout, const Context* context) {
    static std::once_flag once;
    std::call_once(once, [] {
        g_socket_class =
            Builder("__NSCFSocket", &objc::g_nsobject_class).ivar("_impl").method("dealloc", socket_dealloc).finish();
    });
    if (fd < 0) return nullptr;
    Id socket = make_instance(g_socket_class);
    auto* s = new SocketState;
    s->fd = fd;
    s->types = types;
    s->enabled = types;
    s->callout = callout;
    if (context != nullptr) s->context = *context;
    if (s->context.retain != nullptr) s->context.info = const_cast<void*>(s->context.retain(s->context.info));
    state_slot(socket) = s;
    return socket;
}

int socket_native(Id socket) { return socket_of(socket).fd; }
bool socket_is_valid(Id socket) { return socket_of(socket).valid.load(std::memory_order_acquire); }

std::uint64_t socket_flags(Id socket) {
    SocketState& s = socket_of(socket);
    const std::lock_guard lock(s.mutex);
    return s.flags;
}
void socket_set_flags(Id socket, std::uint64_t flags) {
    SocketState& s = socket_of(socket);
    const std::lock_guard lock(s.mutex);
    s.flags = flags;
}

void rearm(Id socket, SocketState& s) {
    if (s.valid.load(std::memory_order_acquire) && s.loop != nullptr) watcher().arm(socket, s);
}

void socket_enable(Id socket, std::uint64_t types) {
    SocketState& s = socket_of(socket);
    const std::lock_guard lock(s.mutex);
    s.enabled |= types & s.types;
    rearm(socket, s);
}
void socket_disable(Id socket, std::uint64_t types) {
    SocketState& s = socket_of(socket);
    const std::lock_guard lock(s.mutex);
    s.enabled &= ~types;
    rearm(socket, s);
}

void socket_invalidate(Id socket) {
    SocketState& s = socket_of(socket);
    Id source = nullptr;
    bool retire = false;
    {
        const std::lock_guard lock(s.mutex);
        if (!s.valid.exchange(false)) return;
        retire = watcher().forget(s);
        source = std::exchange(s.source, nullptr);
        s.loop = nullptr;
    }
    objc::retain(socket);  // the source's reference may be the last
    if (retire) watcher().retire(socket);
    if (source != nullptr) {
        runloop_source_invalidate(source);
        objc::release(source);
    }
    if ((s.flags & kCloseOnInvalidate) != 0) ::close(s.fd);
    if (s.context.release != nullptr) s.context.release(s.context.info);
    s.context.info = nullptr;
    objc::release(socket);
}

// Darwin's sockaddr bytes as CFData, owned.
Id darwin_address(const sockaddr_storage& host, socklen_t length) {
    sockaddr_storage darwin{};
    socklen_t size = sizeof darwin;
    sockaddr_to_darwin(reinterpret_cast<const ::sockaddr*>(&host), length, &darwin, &size);
    return new_data_from(&darwin, size);
}

void call(SocketState& s, Id socket, std::uint64_t type, Id address, const void* data) {
    if (s.callout != nullptr && s.valid.load(std::memory_order_acquire))
        s.callout(socket, type, address, data, s.context.info);
}

void perform_read_kind(SocketState& s, Id socket, std::uint64_t kind) {
    switch (kind) {
    case kRead: call(s, socket, kRead, nullptr, nullptr); break;
    case kAccept: {
        sockaddr_storage peer{};
        socklen_t length = sizeof peer;
        int fd = ::accept4(s.fd, reinterpret_cast<::sockaddr*>(&peer), &length, SOCK_CLOEXEC);
        if (fd < 0) break;
        Id address = darwin_address(peer, length);
        call(s, socket, kAccept, address, &fd);
        objc::release(address);
        break;
    }
    case kData: {
        int available = 0;
        if (::ioctl(s.fd, FIONREAD, &available) != 0 || available < 1) available = 1;
        std::vector<std::uint8_t> buffer(static_cast<std::size_t>(available));
        sockaddr_storage peer{};
        socklen_t length = sizeof peer;
        const ssize_t got =
            ::recvfrom(s.fd, buffer.data(), buffer.size(), 0, reinterpret_cast<::sockaddr*>(&peer), &length);
        const int error = got < 0 ? errno : 0;
        int type = 0;
        socklen_t type_length = sizeof type;
        const bool stream = ::getsockopt(s.fd, SOL_SOCKET, SO_TYPE, &type, &type_length) == 0 && type == SOCK_STREAM;
        // A reset stream stays in error, so it ends like EOF.
        if (got < 0 && (!stream || error == EAGAIN || error == EWOULDBLOCK || error == EINTR)) break;
        Id data = new_data_from(buffer.data(), got > 0 ? static_cast<std::size_t>(got) : 0);
        if (length == 0 && ::getpeername(s.fd, reinterpret_cast<::sockaddr*>(&peer), &length) != 0) length = 0;
        Id address = length != 0 ? darwin_address(peer, length) : nullptr;
        call(s, socket, kData, address, data);
        if (address != nullptr) objc::release(address);
        objc::release(data);
        // EOF stays readable; stop reading, as CF does, or the loop spins on empty data.
        if (got <= 0 && stream) {
            const std::lock_guard lock(s.mutex);
            s.enabled &= ~kReadKinds;
        }
        break;
    }
    default: break;
    }
}

// On the loop's thread. A callback that fired stays off unless its flag
// re-enables it; connect fires once.
void perform(void* info) {
    Id socket = static_cast<Id>(info);
    SocketState& s = socket_of(socket);
    if (!s.valid.load(std::memory_order_acquire)) return;
    const std::uint32_t events = s.pending.exchange(0, std::memory_order_acq_rel);
    const bool readable = (events & (EPOLLIN | EPOLLERR | EPOLLHUP)) != 0;
    const bool writable = (events & (EPOLLOUT | EPOLLERR | EPOLLHUP)) != 0;
    std::uint64_t connect = 0, write = 0, read_kind = 0;
    {
        const std::lock_guard lock(s.mutex);
        if (writable && (s.enabled & kConnect) != 0) {
            connect = kConnect;
            s.enabled &= ~kConnect;
            s.types &= ~kConnect;
        } else if (writable && (s.enabled & kWrite) != 0) {
            write = kWrite;
            if ((s.flags & kReenableWrite) == 0) s.enabled &= ~kWrite;
        }
        if (readable && (s.enabled & kReadKinds) != 0) {
            read_kind = s.enabled & kReadKinds;
            if ((s.flags & read_kind) != read_kind) s.enabled &= ~kReadKinds;
        }
    }
    if (connect != 0) {
        int error = 0;
        socklen_t length = sizeof error;
        ::getsockopt(s.fd, SOL_SOCKET, SO_ERROR, &error, &length);
        const std::int32_t darwin_error = to_darwin_errno(error);
        call(s, socket, kConnect, nullptr, error != 0 ? &darwin_error : nullptr);
    }
    if (write != 0) call(s, socket, kWrite, nullptr, nullptr);
    // A callout above may have invalidated the socket and closed its descriptor.
    if (read_kind != 0 && s.valid.load(std::memory_order_acquire)) perform_read_kind(s, socket, read_kind);
    const std::lock_guard lock(s.mutex);
    rearm(socket, s);
}

const void* source_retain(const void* info) { return objc::retain(static_cast<Id>(const_cast<void*>(info))); }
void source_release(const void* info) { objc::release(static_cast<Id>(const_cast<void*>(info))); }

void source_schedule(void* info, Id loop, Id mode) {
    Id socket = static_cast<Id>(info);
    SocketState& s = socket_of(socket);
    std::string name = utf8_of(mode);
    const std::lock_guard lock(s.mutex);
    if (s.loop != loop) s.modes.clear();
    s.loop = loop;
    if (std::find(s.modes.begin(), s.modes.end(), name) == s.modes.end()) s.modes.push_back(std::move(name));
    rearm(socket, s);
}

void source_cancel(void* info, Id loop, Id mode) {
    Id socket = static_cast<Id>(info);
    SocketState& s = socket_of(socket);
    const std::string name = utf8_of(mode);
    const std::lock_guard lock(s.mutex);
    if (s.loop != loop) return;
    // A mode made common since it was scheduled is cancelled under the common name.
    auto left = std::find(s.modes.begin(), s.modes.end(), name);
    if (left == s.modes.end()) left = s.modes.begin();
    if (left != s.modes.end()) s.modes.erase(left);
    if (!s.modes.empty()) return;
    s.loop = nullptr;
    if (s.watched) {
        const std::uint64_t enabled = std::exchange(s.enabled, 0);
        watcher().arm(socket, s);
        s.enabled = enabled;
    }
}

struct SourceContext {
    CFIndex version;
    void* info;
    const void* (*retain)(const void*);
    void (*release)(const void*);
    void* describe;
    void* equal;
    void* hash;
    void (*schedule)(void*, Id, Id);
    void (*cancel)(void*, Id, Id);
    void (*perform)(void*);
};

// One source per socket; asking again returns it with another reference.
Id socket_create_source(void*, Id socket, CFIndex order) {
    SocketState& s = socket_of(socket);
    {
        const std::lock_guard lock(s.mutex);
        if (s.source != nullptr) return objc::retain(s.source);
        if (!s.valid.load(std::memory_order_acquire)) return nullptr;
    }
    const SourceContext context{0,       socket,  &source_retain,   &source_release, nullptr,
                                nullptr, nullptr, &source_schedule, &source_cancel,  &perform};
    Id source = runloop_source_create(order, &context);
    const std::lock_guard lock(s.mutex);
    if (s.source != nullptr) {
        objc::release(source);
        return objc::retain(s.source);
    }
    s.source = objc::retain(source);
    return source;
}

}  // namespace

void register_cf_socket(loader::HostLibrary& library) {
    define(library, "_CFSocketCreateWithNative", &socket_create_with_native);
    define(library, "_CFSocketCreateRunLoopSource", &socket_create_source);
    define(library, "_CFSocketGetNative", &socket_native);
    define(library, "_CFSocketIsValid", &socket_is_valid);
    define(library, "_CFSocketInvalidate", &socket_invalidate);
    define(library, "_CFSocketEnableCallBacks", &socket_enable);
    define(library, "_CFSocketDisableCallBacks", &socket_disable);
    define(library, "_CFSocketGetSocketFlags", &socket_flags);
    define(library, "_CFSocketSetSocketFlags", &socket_set_flags);
}

}  // namespace nightcap::darwin
