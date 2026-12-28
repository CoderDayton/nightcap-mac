// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// kqueue and kevent on epoll, named semaphores, termios, sendfile and connectx.
//
// A kqueue is an epoll descriptor plus a table of knotes. Descriptors for
// EVFILT_READ/WRITE join the epoll set directly; timers, signals and processes
// own a timerfd, signalfd or pidfd; vnodes share one inotify descriptor per
// kqueue; EVFILT_USER needs none. One eventfd per kqueue wakes waiters when a
// change makes a knote ready. close() drops the knotes of a descriptor, as
// Darwin does, and a kqueue's state with its own descriptor.

#include <fcntl.h>
#include <netinet/tcp.h>
#include <semaphore.h>
#include <signal.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/sendfile.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/timerfd.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <unordered_map>
#include <utility>
#include <vector>

#include "clock.h"
#include "errno.h"
#include "generated/abi.h"
#include "generated/translate.h"
#include "kqueue.h"
#include "mach/ipc_watch.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/graphics/pacing.h"
#include "open_flags.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

using Kevent = abi::kevent;

constexpr std::uint16_t ev(int flag) { return static_cast<std::uint16_t>(flag); }

constexpr std::uint16_t kBehavior =
    ev(abi::DARWIN_EV_ONESHOT | abi::DARWIN_EV_CLEAR | abi::DARWIN_EV_DISPATCH | abi::DARWIN_EV_RECEIPT);

// epoll data: the kind in the top byte, then a knote id or a descriptor.
enum class Kind : std::uint64_t { Wake = 1, Inotify, Fd, Knote };
constexpr std::uint64_t kPayload = (std::uint64_t{1} << 56) - 1;
constexpr std::uint64_t token(Kind kind, std::uint64_t payload) {
    return (static_cast<std::uint64_t>(kind) << 56) | (payload & kPayload);
}

int host_errno_darwin() { return to_darwin_errno(errno); }

struct Knote {
    std::uint64_t id = 0;
    std::uint64_t ident = 0;
    std::int16_t filter = 0;
    std::uint16_t flags = 0;    // kBehavior bits from EV_ADD
    std::uint32_t sfflags = 0;  // requested notes; the user value for EVFILT_USER
    std::int64_t sdata = 0;
    void* udata = nullptr;
    bool enabled = true;
    bool queued = false;
    bool always_ready = false;         // READ/WRITE on a file epoll can't watch
    std::uint32_t pending = 0;         // epoll bits (READ/WRITE), notes (VNODE)
    bool triggered = false;            // EVFILT_USER
    int fd = -1;                       // owned timerfd, signalfd, pidfd or eventfd
    std::shared_ptr<void> port_watch;  // EVFILT_MACHPORT: dropped before fd closes
    bool polled = false;
    int wd = -1;
    std::uint64_t size = 0;
    std::uint64_t nlink = 0;
};

struct FdEntry {
    std::uint32_t events = 0;
    std::uint64_t generation = 0;
};

bool fd_ident(std::uint64_t ident, int& fd) {
    if (ident > static_cast<std::uint64_t>(INT_MAX)) return false;
    fd = static_cast<int>(ident);
    return ::fcntl(fd, F_GETFD) >= 0;
}

bool watches_fd(std::int16_t filter) {
    return filter == abi::DARWIN_EVFILT_READ || filter == abi::DARWIN_EVFILT_WRITE ||
           filter == abi::DARWIN_EVFILT_VNODE;
}

// Which kqueues hold knotes on a descriptor, so close() visits only those. A
// leaf lock: nothing else is taken while it is held. Never destroyed.
struct Watchers {
    std::mutex mutex;
    std::unordered_map<int, std::unordered_map<int, int>> by_fd;  // fd -> kqueue -> knotes
};

Watchers& watchers() {
    static Watchers* instance = new Watchers;
    return *instance;
}

void note_watch(int fd, int kq, int delta) {
    Watchers& w = watchers();
    std::lock_guard lock(w.mutex);
    auto& queues = w.by_fd[fd];
    if ((queues[kq] += delta) <= 0) queues.erase(kq);
    if (queues.empty()) w.by_fd.erase(fd);
}

std::vector<int> watching(int fd) {
    Watchers& w = watchers();
    std::lock_guard lock(w.mutex);
    std::vector<int> out;
    if (const auto it = w.by_fd.find(fd); it != w.by_fd.end()) {
        for (const auto& [kq, count] : it->second) out.push_back(kq);
    }
    return out;
}

class Kqueue {
public:
    Kqueue(int epoll, int wake) : epoll_(epoll), wake_(wake) {}
    ~Kqueue() {
        for (auto& [key, knote] : knotes_) {
            knote->port_watch.reset();
            if (knote->fd >= 0) ::close(knote->fd);
        }
        if (inotify_ >= 0) ::close(inotify_);
        ::close(wake_);
    }
    Kqueue(const Kqueue&) = delete;
    Kqueue& operator=(const Kqueue&) = delete;

    int apply(const Kevent& change) {
        Knote* k = find(change.ident, change.filter);
        if (change.flags & abi::DARWIN_EV_DELETE) {
            if (k == nullptr) return abi::DARWIN_ENOENT;
            remove(k);
            return 0;
        }
        if (k == nullptr) {
            if ((change.flags & abi::DARWIN_EV_ADD) == 0) return abi::DARWIN_ENOENT;
            if (const int error = check_filter(change.filter)) return error;
            return add(change);
        }
        k->udata = change.udata;
        if (change.flags & abi::DARWIN_EV_ADD) {
            k->flags = change.flags & kBehavior;
            if (const int error = modify(*k, change)) return error;
        } else {
            touch(*k, change);
        }
        if (change.flags & abi::DARWIN_EV_DISABLE) {
            k->enabled = false;
        } else if (change.flags & (abi::DARWIN_EV_ENABLE | abi::DARWIN_EV_ADD)) {
            k->enabled = true;
        }
        return refresh(*k);
    }

    bool take_wake() {
        const bool wake = enqueued_ != wake_mark_;
        wake_mark_ = enqueued_;
        return wake;
    }

    void wake() {
        const std::uint64_t one = 1;
        [[maybe_unused]] const ssize_t written = ::write(wake_, &one, sizeof one);
    }

    void dispatch(const epoll_event& event) {
        const std::uint64_t data = event.data.u64;
        const auto kind = static_cast<Kind>(data >> 56);
        const std::uint64_t payload = data & kPayload;
        switch (kind) {
        case Kind::Wake: {
            std::uint64_t count;
            [[maybe_unused]] const ssize_t got = ::read(wake_, &count, sizeof count);
            break;
        }
        case Kind::Inotify: read_inotify(); break;
        case Kind::Fd: {
            const int fd = static_cast<int>(payload & 0xffffffffu);
            const auto it = fds_.find(fd);
            if (it == fds_.end() || (it->second.generation & 0xffffff) != payload >> 32) break;
            const std::uint32_t bits = event.events;
            constexpr std::uint32_t kRead = EPOLLIN | EPOLLRDHUP | EPOLLHUP | EPOLLERR;
            constexpr std::uint32_t kWrite = EPOLLOUT | EPOLLHUP | EPOLLERR;
            if (Knote* r = find(static_cast<std::uint64_t>(fd), abi::DARWIN_EVFILT_READ); r && (bits & kRead)) {
                r->pending |= bits;
                if (r->enabled && !r->always_ready) enqueue(*r);
            }
            if (Knote* w = find(static_cast<std::uint64_t>(fd), abi::DARWIN_EVFILT_WRITE); w && (bits & kWrite)) {
                w->pending |= bits;
                if (w->enabled && !w->always_ready) enqueue(*w);
            }
            break;
        }
        case Kind::Knote: {
            const auto it = by_id_.find(payload);
            if (it != by_id_.end() && it->second->enabled) enqueue(*it->second);
            break;
        }
        }
    }

    int drain(Kevent* out, int capacity) {
        int n = 0;
        std::vector<std::uint64_t> again;
        while (n < capacity && !ready_.empty()) {
            const std::uint64_t id = ready_.front();
            ready_.pop_front();
            const auto it = by_id_.find(id);
            if (it == by_id_.end()) continue;
            Knote& k = *it->second;
            k.queued = false;
            if (!k.enabled) continue;
            Kevent event{};
            if (!emit(k, event)) continue;
            out[n++] = event;
            if (finish(k)) again.push_back(id);
        }
        for (const std::uint64_t id : again) {
            const auto it = by_id_.find(id);
            if (it == by_id_.end() || it->second->queued) continue;
            it->second->queued = true;
            ready_.push_back(id);
        }
        return n;
    }

    bool has_ready() const { return !ready_.empty(); }

    // Once its descriptor is closing, the number may name a new kqueue: stop
    // indexing under it.
    void drop_watches() {
        if (closed_) return;
        for (const auto& [key, knote] : knotes_) {
            if (watches_fd(knote->filter)) note_watch(static_cast<int>(knote->ident), epoll_, -1);
        }
        closed_ = true;
    }

    // The descriptor it went by is closing, and `fd` is a copy of it.
    void move_to(int fd) {
        if (closed_) return;
        for (const auto& [key, knote] : knotes_) {
            if (!watches_fd(knote->filter)) continue;
            note_watch(static_cast<int>(knote->ident), epoll_, -1);
            note_watch(static_cast<int>(knote->ident), fd, 1);
        }
        epoll_ = fd;
    }

    void forget_fd(int fd) {
        for (const int filter : {abi::DARWIN_EVFILT_READ, abi::DARWIN_EVFILT_WRITE, abi::DARWIN_EVFILT_VNODE}) {
            if (Knote* k = find(static_cast<std::uint64_t>(fd), static_cast<std::int16_t>(filter))) remove(k);
        }
    }

    std::mutex mutex;

private:
    using Key = std::pair<std::uint64_t, std::int16_t>;

    Knote* find(std::uint64_t ident, std::int16_t filter) {
        const auto it = knotes_.find(Key{ident, filter});
        return it == knotes_.end() ? nullptr : it->second.get();
    }

    static int check_filter(std::int16_t filter) {
        switch (filter) {
        case abi::DARWIN_EVFILT_READ:
        case abi::DARWIN_EVFILT_WRITE:
        case abi::DARWIN_EVFILT_VNODE:
        case abi::DARWIN_EVFILT_PROC:
        case abi::DARWIN_EVFILT_SIGNAL:
        case abi::DARWIN_EVFILT_TIMER:
        case abi::DARWIN_EVFILT_USER:
        case abi::DARWIN_EVFILT_MACHPORT: return 0;
        case abi::DARWIN_EVFILT_AIO:
        case abi::DARWIN_EVFILT_FS:
        case abi::DARWIN_EVFILT_VM:
        case abi::DARWIN_EVFILT_EXCEPT: return abi::DARWIN_ENOTSUP;
        default: return abi::DARWIN_EINVAL;
        }
    }

    void enqueue(Knote& k) {
        if (k.queued) return;
        k.queued = true;
        ready_.push_back(k.id);
        ++enqueued_;
    }

    int add(const Kevent& change) {
        auto owned = std::make_unique<Knote>();
        Knote& k = *owned;
        k.id = ++next_id_;
        k.ident = change.ident;
        k.filter = change.filter;
        k.flags = change.flags & kBehavior;
        k.udata = change.udata;
        k.enabled = (change.flags & abi::DARWIN_EV_DISABLE) == 0;
        int error = 0;
        int fd = -1;
        switch (k.filter) {
        case abi::DARWIN_EVFILT_READ:
        case abi::DARWIN_EVFILT_WRITE:
            if (!fd_ident(k.ident, fd)) error = abi::DARWIN_EBADF;
            break;
        case abi::DARWIN_EVFILT_VNODE:
            if (!fd_ident(k.ident, fd)) error = abi::DARWIN_EBADF;
            break;
        default: break;
        }
        if (error != 0) return error;
        knotes_.emplace(Key{k.ident, k.filter}, std::move(owned));
        by_id_.emplace(k.id, &k);
        if (watches_fd(k.filter) && !closed_) note_watch(fd, epoll_, 1);
        error = modify(k, change);
        if (error == 0) error = refresh(k);
        if (error != 0) remove(&k);
        return error;
    }

    int modify(Knote& k, const Kevent& change) {
        switch (k.filter) {
        case abi::DARWIN_EVFILT_TIMER: return arm_timer(k, change);
        case abi::DARWIN_EVFILT_USER: touch(k, change); return 0;
        case abi::DARWIN_EVFILT_SIGNAL: return k.fd >= 0 ? 0 : open_signal(k);
        case abi::DARWIN_EVFILT_PROC: k.sfflags = change.fflags; return k.fd >= 0 ? 0 : open_proc(k);
        case abi::DARWIN_EVFILT_MACHPORT: return k.fd >= 0 ? 0 : open_machport(k);
        case abi::DARWIN_EVFILT_VNODE:
            if (k.wd >= 0 && k.sfflags == change.fflags) return 0;
            unwatch(k);
            k.sfflags = change.fflags;
            return watch(k);
        default: return 0;
        }
    }

    void touch(Knote& k, const Kevent& change) {
        if (k.filter != abi::DARWIN_EVFILT_USER) return;
        const std::uint32_t value = change.fflags & abi::DARWIN_NOTE_FFLAGSMASK;
        switch (change.fflags & abi::DARWIN_NOTE_FFCTRLMASK) {
        case abi::DARWIN_NOTE_FFAND: k.sfflags &= value; break;
        case abi::DARWIN_NOTE_FFOR: k.sfflags |= value; break;
        case abi::DARWIN_NOTE_FFCOPY: k.sfflags = value; break;
        default: break;
        }
        k.sdata = change.data;
        if (change.fflags & abi::DARWIN_NOTE_TRIGGER) k.triggered = true;
    }

    int refresh(Knote& k) {
        switch (k.filter) {
        case abi::DARWIN_EVFILT_READ:
        case abi::DARWIN_EVFILT_WRITE: {
            if (const int error = sync_fd(static_cast<int>(k.ident))) return error;
            if (k.enabled && k.always_ready) enqueue(k);
            return 0;
        }
        case abi::DARWIN_EVFILT_TIMER:
        case abi::DARWIN_EVFILT_SIGNAL:
        case abi::DARWIN_EVFILT_PROC: return poll_owned(k);
        case abi::DARWIN_EVFILT_MACHPORT:
            // A message already queued, or still queued on re-enable, has no write of its own.
            if (k.enabled && ipc::ready(static_cast<mach::Name>(k.ident)) != 0) signal_owned(k);
            return poll_owned(k);
        case abi::DARWIN_EVFILT_USER:
            if (k.enabled && k.triggered) enqueue(k);
            return 0;
        case abi::DARWIN_EVFILT_VNODE:
            if (k.enabled && k.pending != 0) enqueue(k);
            return 0;
        default: return 0;
        }
    }

    void remove(Knote* k) {
        k->port_watch.reset();
        if (k->fd >= 0) ::close(k->fd);
        unwatch(*k);
        const std::uint64_t ident = k->ident;
        const std::int16_t filter = k->filter;
        by_id_.erase(k->id);
        knotes_.erase(Key{ident, filter});
        if (watches_fd(filter) && !closed_) note_watch(static_cast<int>(ident), epoll_, -1);
        if (filter == abi::DARWIN_EVFILT_READ || filter == abi::DARWIN_EVFILT_WRITE) sync_fd(static_cast<int>(ident));
    }

    // One epoll entry per descriptor carries both directions. It is
    // edge-triggered only when every knote on it has EV_CLEAR.
    int sync_fd(int fd) {
        Knote* knotes[] = {
            find(static_cast<std::uint64_t>(fd), abi::DARWIN_EVFILT_READ),
            find(static_cast<std::uint64_t>(fd), abi::DARWIN_EVFILT_WRITE)};
        std::uint32_t events = 0;
        bool clear = true;
        for (Knote* k : knotes) {
            if (k == nullptr || !k->enabled || k->always_ready) continue;
            events |= k->filter == abi::DARWIN_EVFILT_READ ? EPOLLIN | EPOLLRDHUP : EPOLLOUT;
            clear = clear && (k->flags & abi::DARWIN_EV_CLEAR) != 0;
        }
        if (events != 0 && clear) events |= EPOLLET;
        const auto it = fds_.find(fd);
        if (events == 0) {
            if (it != fds_.end()) {
                ::epoll_ctl(epoll_, EPOLL_CTL_DEL, fd, nullptr);
                fds_.erase(it);
            }
            return 0;
        }
        if (it != fds_.end()) {
            if (it->second.events == events) return 0;
            epoll_event event{
                events,
                {.u64 = token(Kind::Fd, (it->second.generation & 0xffffff) << 32 | static_cast<std::uint32_t>(fd))}};
            if (::epoll_ctl(epoll_, EPOLL_CTL_MOD, fd, &event) == 0) {
                it->second.events = events;
                return 0;
            }
            if (errno != ENOENT) return host_errno_darwin();
            fds_.erase(it);
        }
        const std::uint64_t generation = ++next_id_;
        epoll_event event{
            events, {.u64 = token(Kind::Fd, (generation & 0xffffff) << 32 | static_cast<std::uint32_t>(fd))}};
        if (::epoll_ctl(epoll_, EPOLL_CTL_ADD, fd, &event) == 0) {
            fds_[fd] = FdEntry{events, generation};
            return 0;
        }
        if (errno != EPERM) return host_errno_darwin();
        // Regular files and directories: always ready, as on Darwin.
        for (Knote* k : knotes) {
            if (k == nullptr || k->always_ready) continue;
            k->always_ready = true;
            if (k->enabled) enqueue(*k);
        }
        return 0;
    }

    int poll_owned(Knote& k) {
        const bool want = k.enabled && k.fd >= 0;
        if (want == k.polled) return 0;
        if (want) {
            epoll_event event{EPOLLIN, {.u64 = token(Kind::Knote, k.id)}};
            if (::epoll_ctl(epoll_, EPOLL_CTL_ADD, k.fd, &event) != 0) return host_errno_darwin();
        } else {
            ::epoll_ctl(epoll_, EPOLL_CTL_DEL, k.fd, nullptr);
        }
        k.polled = want;
        return 0;
    }

    int arm_timer(Knote& k, const Kevent& change) {
        if (change.data < 0) return abi::DARWIN_EINVAL;
        std::int64_t unit = 1'000'000;
        if (change.fflags & abi::DARWIN_NOTE_SECONDS) unit = 1'000'000'000;
        if (change.fflags & abi::DARWIN_NOTE_USECONDS) unit = 1'000;
        // mach_absolute_time counts nanoseconds here.
        if (change.fflags & (abi::DARWIN_NOTE_NSECONDS | abi::DARWIN_NOTE_MACHTIME)) unit = 1;
        const std::int64_t limit = INT64_MAX / unit;
        std::int64_t ns = change.data > limit ? INT64_MAX : change.data * unit;
        const bool periodic =
            (change.fflags & abi::DARWIN_NOTE_ABSOLUTE) == 0 && (k.flags & abi::DARWIN_EV_ONESHOT) == 0;
        bool absolute = (change.fflags & abi::DARWIN_NOTE_ABSOLUTE) != 0;
        if (absolute && (change.fflags & abi::DARWIN_NOTE_MACHTIME) != 0) {
            // A mach_absolute_time deadline: timerfd can't use mach time's clock, so wait out the difference.
            timespec now{};
            ::clock_gettime(kUptimeClock, &now);
            ns = std::max<std::int64_t>(0, ns - (now.tv_sec * 1'000'000'000 + now.tv_nsec));
            absolute = false;
        }
        const int fd = ::timerfd_create(absolute ? CLOCK_REALTIME : CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
        if (fd < 0) return host_errno_darwin();
        const auto spec = [](std::int64_t value) { return timespec{value / 1'000'000'000, value % 1'000'000'000}; };
        itimerspec timer{};
        timer.it_value = spec(std::max<std::int64_t>(ns, 1));
        if (periodic) timer.it_interval = spec(ns);
        if (::timerfd_settime(fd, absolute ? TFD_TIMER_ABSTIME : 0, &timer, nullptr) != 0) {
            const int error = host_errno_darwin();
            ::close(fd);
            return error;
        }
        if (k.fd >= 0) ::close(k.fd);
        k.fd = fd;
        k.polled = false;
        k.sfflags = change.fflags;
        k.sdata = change.data;
        return 0;
    }

    int open_signal(Knote& k) {
        const int host = k.ident < static_cast<std::uint64_t>(abi::DARWIN_NSIG)
                             ? generated::signal_to_host(static_cast<int>(k.ident), -1)
                             : -1;
        if (host <= 0) return abi::DARWIN_EINVAL;
        sigset_t set;
        sigemptyset(&set);
        sigaddset(&set, host);
        k.fd = ::signalfd(-1, &set, SFD_NONBLOCK | SFD_CLOEXEC);
        return k.fd < 0 ? host_errno_darwin() : 0;
    }

    int open_machport(Knote& k) {
        k.fd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (k.fd < 0) return host_errno_darwin();
        int error = 0;
        k.port_watch = ipc::watch(static_cast<mach::Name>(k.ident), k.fd, error);
        return k.port_watch ? 0 : error;
    }

    static void signal_owned(Knote& k) {
        const std::uint64_t one = 1;
        [[maybe_unused]] const ssize_t written = ::write(k.fd, &one, sizeof one);
    }

    int open_proc(Knote& k) {
        if (k.ident == 0 || k.ident > static_cast<std::uint64_t>(INT_MAX)) return abi::DARWIN_ESRCH;
        // glibc's <sys/pidfd.h> declares pidfd_open without C linkage. Its descriptors are close-on-exec.
        k.fd = static_cast<int>(::syscall(SYS_pidfd_open, static_cast<pid_t>(k.ident), 0u));
        return k.fd < 0 ? host_errno_darwin() : 0;
    }

    static std::uint32_t inotify_mask(std::uint32_t notes) {
        std::uint32_t mask = IN_DELETE_SELF | IN_MASK_ADD;
        if (notes & (abi::DARWIN_NOTE_WRITE | abi::DARWIN_NOTE_EXTEND)) mask |= IN_MODIFY;
        if (notes & (abi::DARWIN_NOTE_ATTRIB | abi::DARWIN_NOTE_LINK | abi::DARWIN_NOTE_DELETE)) mask |= IN_ATTRIB;
        if (notes & abi::DARWIN_NOTE_RENAME) mask |= IN_MOVE_SELF;
        return mask;
    }

    int watch(Knote& k) {
        if (inotify_ < 0) {
            const int fd = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
            if (fd < 0) return host_errno_darwin();
            epoll_event event{EPOLLIN, {.u64 = token(Kind::Inotify, 0)}};
            if (::epoll_ctl(epoll_, EPOLL_CTL_ADD, fd, &event) != 0) {
                const int error = host_errno_darwin();
                ::close(fd);
                return error;
            }
            inotify_ = fd;
        }
        char path[32];
        std::snprintf(path, sizeof path, "/proc/self/fd/%d", static_cast<int>(k.ident));
        const int wd = ::inotify_add_watch(inotify_, path, inotify_mask(k.sfflags));
        if (wd < 0) return host_errno_darwin();
        k.wd = wd;
        snapshot(k);
        watches_[wd].push_back(k.id);
        return 0;
    }

    void unwatch(Knote& k) {
        if (k.wd < 0) return;
        const auto it = watches_.find(k.wd);
        if (it != watches_.end()) {
            std::erase(it->second, k.id);
            if (it->second.empty()) {
                ::inotify_rm_watch(inotify_, k.wd);
                watches_.erase(it);
            }
        }
        k.wd = -1;
    }

    static void snapshot(Knote& k) {
        struct stat st{};
        if (::fstat(static_cast<int>(k.ident), &st) != 0) return;
        k.size = static_cast<std::uint64_t>(st.st_size);
        k.nlink = st.st_nlink;
    }

    void read_inotify() {
        alignas(inotify_event) char buffer[4096];
        for (;;) {
            const ssize_t length = ::read(inotify_, buffer, sizeof buffer);
            if (length <= 0) return;
            for (ssize_t at = 0; at < length;) {
                inotify_event header;
                std::memcpy(&header, buffer + at, sizeof header);
                at += static_cast<ssize_t>(sizeof header + header.len);
                const auto it = watches_.find(header.wd);
                if (it == watches_.end()) continue;
                const std::vector<std::uint64_t> ids = it->second;
                if (header.mask & IN_IGNORED) watches_.erase(it);
                for (const std::uint64_t id : ids) {
                    const auto k = by_id_.find(id);
                    if (k != by_id_.end()) note_vnode(*k->second, header.mask);
                }
            }
        }
    }

    void note_vnode(Knote& k, std::uint32_t mask) {
        if (mask & IN_IGNORED) {
            k.wd = -1;
            return;
        }
        const std::uint64_t size = k.size;
        const std::uint64_t nlink = k.nlink;
        snapshot(k);
        std::uint32_t notes = 0;
        if (mask & IN_MODIFY) {
            notes |= abi::DARWIN_NOTE_WRITE;
            if (k.size > size) notes |= abi::DARWIN_NOTE_EXTEND;
        }
        if (mask & IN_ATTRIB) {
            notes |= abi::DARWIN_NOTE_ATTRIB;
            if (k.nlink != nlink) notes |= abi::DARWIN_NOTE_LINK;
            // An unlink while we hold the file open shows only as a link-count change.
            if (k.nlink < nlink) notes |= abi::DARWIN_NOTE_DELETE;
        }
        if (mask & IN_DELETE_SELF) notes |= abi::DARWIN_NOTE_DELETE;
        if (mask & IN_MOVE_SELF) notes |= abi::DARWIN_NOTE_RENAME;
        if (mask & IN_UNMOUNT) notes |= abi::DARWIN_NOTE_REVOKE;
        k.pending |= notes & k.sfflags;
        if (k.pending != 0 && k.enabled) enqueue(k);
    }

    static std::int64_t readable_bytes(int fd, bool file) {
        if (file) {
            struct stat st{};
            const off_t at = ::lseek(fd, 0, SEEK_CUR);
            if (::fstat(fd, &st) != 0 || at < 0) return 0;
            return std::max<std::int64_t>(0, st.st_size - at);
        }
        int count = 0;
        if (::ioctl(fd, FIONREAD, &count) != 0) return 1;  // a listening socket
        return count;
    }

    static std::int64_t writable_bytes(int fd) {
        int size = 0;
        int queued = 0;
        socklen_t length = sizeof size;
        if (::getsockopt(fd, SOL_SOCKET, SO_SNDBUF, &size, &length) == 0) {
            if (::ioctl(fd, TIOCOUTQ, &queued) != 0) queued = 0;
        } else {
            size = ::fcntl(fd, F_GETPIPE_SZ);
            if (size < 0 || ::ioctl(fd, FIONREAD, &queued) != 0) return 0;
        }
        return std::max(0, size - queued);
    }

    static std::int64_t exit_status(const siginfo_t& info) {
        const int sig = generated::signal_to_darwin(info.si_status, info.si_status);
        switch (info.si_code) {
        case CLD_EXITED: return (info.si_status & 0xff) << 8;
        case CLD_KILLED: return sig;
        case CLD_DUMPED: return sig | 0x80;
        default: return 0;
        }
    }

    // Fills event from k; false when it turns out not to be ready.
    bool emit(Knote& k, Kevent& event) {
        event.ident = k.ident;
        event.filter = k.filter;
        event.flags = k.flags;
        event.udata = k.udata;
        const int fd = static_cast<int>(k.ident);
        switch (k.filter) {
        case abi::DARWIN_EVFILT_READ:
            event.data = readable_bytes(fd, k.always_ready);
            if (k.pending & (EPOLLRDHUP | EPOLLHUP | EPOLLERR)) event.flags |= ev(abi::DARWIN_EV_EOF);
            return true;
        case abi::DARWIN_EVFILT_WRITE:
            event.data = k.always_ready ? 0 : writable_bytes(fd);
            if (k.pending & (EPOLLHUP | EPOLLERR)) event.flags |= ev(abi::DARWIN_EV_EOF);
            return true;
        case abi::DARWIN_EVFILT_TIMER: {
            std::uint64_t count = 0;
            if (::read(k.fd, &count, sizeof count) != static_cast<ssize_t>(sizeof count)) return false;
            event.data = static_cast<std::int64_t>(count);
            return true;
        }
        case abi::DARWIN_EVFILT_SIGNAL: {
            signalfd_siginfo info;
            std::int64_t count = 0;
            while (::read(k.fd, &info, sizeof info) == static_cast<ssize_t>(sizeof info)) ++count;
            event.data = count;
            return count > 0;
        }
        case abi::DARWIN_EVFILT_PROC: {
            siginfo_t info{};
            const int waited = ::waitid(P_PIDFD, static_cast<id_t>(k.fd), &info, WEXITED | WNOWAIT | WNOHANG);
            // Not our child (ECHILD): a readable pidfd still means it exited.
            if (waited == 0 && info.si_pid == 0) return false;
            event.flags |= ev(abi::DARWIN_EV_EOF | abi::DARWIN_EV_ONESHOT);
            event.fflags = k.sfflags & abi::DARWIN_NOTE_EXIT;
            if (waited == 0 && (k.sfflags & abi::DARWIN_NOTE_EXITSTATUS)) {
                event.fflags |= abi::DARWIN_NOTE_EXITSTATUS;
                event.data = exit_status(info);
            }
            return true;
        }
        case abi::DARWIN_EVFILT_USER:
            event.fflags = k.sfflags;
            event.data = k.sdata;
            return true;
        case abi::DARWIN_EVFILT_VNODE: event.fflags = k.pending; return k.pending != 0;
        case abi::DARWIN_EVFILT_MACHPORT: {
            std::uint64_t count = 0;
            [[maybe_unused]] const ssize_t drained = ::read(k.fd, &count, sizeof count);
            if (ipc::vanished(k.port_watch)) {
                if (k.pending != 0) return false;  // xnu reports one last EOF, then nothing
                k.pending = 1;
                event.flags |= ev(abi::DARWIN_EV_EOF);
                return true;
            }
            const mach::Name member = ipc::ready(static_cast<mach::Name>(k.ident));
            event.data = member;  // xnu returns the receiving name when not asked to receive
            return member != 0;
        }
        default: return false;
        }
    }

    // After delivery; true to deliver again on the next call (level-triggered).
    bool finish(Knote& k) {
        const bool clear = (k.flags & abi::DARWIN_EV_CLEAR) != 0;
        bool again = false;
        switch (k.filter) {
        case abi::DARWIN_EVFILT_READ:
        case abi::DARWIN_EVFILT_WRITE:
            k.pending = 0;
            again = k.always_ready && !clear;
            break;
        case abi::DARWIN_EVFILT_USER:
            if (clear) {
                k.triggered = false;
                k.sfflags = 0;
            }
            again = k.triggered;
            break;
        case abi::DARWIN_EVFILT_VNODE: k.pending = 0; break;
        case abi::DARWIN_EVFILT_MACHPORT: again = !clear && ipc::ready(static_cast<mach::Name>(k.ident)) != 0; break;
        case abi::DARWIN_EVFILT_PROC: remove(&k); return false;
        default: break;
        }
        if (k.flags & abi::DARWIN_EV_ONESHOT) {
            remove(&k);
            return false;
        }
        if (k.flags & abi::DARWIN_EV_DISPATCH) {
            k.enabled = false;
            refresh(k);
            return false;
        }
        return again;
    }

    int epoll_;
    int wake_;
    int inotify_ = -1;
    std::uint64_t next_id_ = 0;
    std::uint64_t enqueued_ = 0;
    std::uint64_t wake_mark_ = 0;
    bool closed_ = false;
    std::map<Key, std::unique_ptr<Knote>> knotes_;
    std::unordered_map<std::uint64_t, Knote*> by_id_;
    std::unordered_map<int, FdEntry> fds_;
    std::unordered_map<int, std::vector<std::uint64_t>> watches_;
    std::deque<std::uint64_t> ready_;
};

// Lock order: Registry::mutex, then a Kqueue's mutex. Never destroyed, since
// close may run during exit.
struct Registry {
    std::mutex mutex;
    std::unordered_map<int, std::shared_ptr<Kqueue>> queues;
    std::atomic<std::size_t> count{0};
};

Registry& registry() {
    static Registry* instance = new Registry;
    return *instance;
}

std::shared_ptr<Kqueue> find_kqueue(int fd) {
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    const auto it = r.queues.find(fd);
    return it == r.queues.end() ? nullptr : it->second;
}

int darwin_kqueue() {
    const int epoll = ::epoll_create1(EPOLL_CLOEXEC);
    if (epoll < 0) return darwin_error(host_errno_darwin());
    const int wake = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    epoll_event event{EPOLLIN, {.u64 = token(Kind::Wake, 0)}};
    if (wake < 0 || ::epoll_ctl(epoll, EPOLL_CTL_ADD, wake, &event) != 0) {
        const int error = host_errno_darwin();
        if (wake >= 0) ::close(wake);
        ::close(epoll);
        return darwin_error(error);
    }
    std::shared_ptr<Kqueue> queue;
    try {
        queue = std::make_shared<Kqueue>(epoll, wake);
        Registry& r = registry();
        std::lock_guard lock(r.mutex);
        r.queues.insert_or_assign(epoll, std::move(queue));
        r.count.store(r.queues.size(), std::memory_order_release);
    } catch (const std::bad_alloc&) {
        if (!queue) ::close(wake);
        ::close(epoll);
        return darwin_error(abi::DARWIN_ENOMEM);
    }
    return epoll;
}

timespec monotonic_now() {
    timespec now{};
    ::clock_gettime(CLOCK_MONOTONIC, &now);
    return now;
}

std::int64_t nanoseconds(const timespec& t) { return t.tv_sec * 1'000'000'000 + t.tv_nsec; }

int wait_events(Kqueue& queue, int epoll, Kevent* out, int capacity, const timespec* timeout) {
    const std::int64_t deadline = timeout != nullptr ? nanoseconds(monotonic_now()) + nanoseconds(*timeout) : 0;
    if (timeout != nullptr && timeout->tv_sec == 0 && timeout->tv_nsec == 0) ipc::link::catch_up();
    epoll_event events[64];
    for (;;) {
        int n;
        bool ready;
        {
            std::lock_guard lock(queue.mutex);
            n = queue.drain(out, capacity);
            ready = queue.has_ready();
        }
        if (n == capacity) return n;
        timespec wait{};
        const timespec* wait_for = &wait;
        bool last = n > 0 || ready;
        if (!last) {
            if (timeout != nullptr) {
                const std::int64_t left = std::max<std::int64_t>(0, deadline - nanoseconds(monotonic_now()));
                wait = {left / 1'000'000'000, left % 1'000'000'000};
                last = left == 0;
            } else {
                wait_for = nullptr;
            }
        }
        // Every ready entry, not just capacity: the queue's own wake token would
        // otherwise take a one-event caller's slot. The surplus stays queued.
        const std::uint64_t start = graphics::pacing::Now();
        const int got = ::epoll_pwait2(epoll, events, 64, wait_for, nullptr);
        const std::uint64_t end = graphics::pacing::Now();
        graphics::pacing::Record(graphics::pacing::Wait::kKevent, start, end);
        if (got == 0 && wait_for != nullptr && graphics::pacing::ToNs(wait) > 0) {
            graphics::pacing::TimedOut(graphics::pacing::ToNs(wait), end - start);
        }
        if (got < 0) {
            if (n > 0) return n;
            return darwin_error(host_errno_darwin());
        }
        {
            std::lock_guard lock(queue.mutex);
            for (int i = 0; i < got; ++i) queue.dispatch(events[i]);
            n += queue.drain(out + n, capacity - n);
        }
        if (n > 0 || (last && !ready)) return n;
    }
}

// The change and event lists may be one buffer: each change is copied out
// before an error event can overwrite its slot, and errors only fill slots
// already read.
int darwin_kevent(int kq, const Kevent* changes, int nchanges, Kevent* events, int nevents, const timespec* timeout) {
    if (nchanges < 0 || nevents < 0) return darwin_error(abi::DARWIN_EINVAL);
    if (timeout != nullptr && (timeout->tv_sec < 0 || timeout->tv_nsec < 0 || timeout->tv_nsec >= 1'000'000'000)) {
        return darwin_error(abi::DARWIN_EINVAL);
    }
    const std::shared_ptr<Kqueue> queue = find_kqueue(kq);
    if (!queue) return darwin_error(abi::DARWIN_EBADF);
    int n = 0;
    {
        std::lock_guard lock(queue->mutex);
        for (int i = 0; i < nchanges; ++i) {
            const Kevent change = changes[i];
            const int error = queue->apply(change);
            if (error == 0 && (change.flags & abi::DARWIN_EV_RECEIPT) == 0) continue;
            if (n < nevents) {
                Kevent& out = events[n++];
                out = change;
                out.flags = static_cast<std::uint16_t>(change.flags | abi::DARWIN_EV_ERROR);
                out.data = error;
            } else if (error != 0) {
                if (queue->take_wake()) queue->wake();
                return darwin_error(error);
            }
        }
        if (queue->take_wake()) queue->wake();
    }
    if (n > 0 || nevents == 0) return n;
    return wait_events(*queue, kq, events, nevents, timeout);
}

// Runs before the host close, while fd still names the file.
void forget_descriptor(int fd) {
    Registry& r = registry();
    if (r.count.load(std::memory_order_acquire) == 0) return;
    std::shared_ptr<Kqueue> closing;
    int copy = -1;
    std::vector<std::shared_ptr<Kqueue>> queues;
    const std::vector<int> watched_by = watching(fd);
    {
        std::lock_guard lock(r.mutex);
        if (const auto it = r.queues.find(fd); it != r.queues.end()) {
            closing = std::move(it->second);
            r.queues.erase(it);
            r.count.store(r.queues.size(), std::memory_order_release);
            for (const auto& [other, queue] : r.queues) {
                if (queue == closing) copy = other;
            }
        }
        for (const int kq : watched_by) {
            if (const auto it = r.queues.find(kq); it != r.queues.end()) queues.push_back(it->second);
        }
    }
    if (closing) {
        std::lock_guard lock(closing->mutex);
        if (copy >= 0) {
            closing->move_to(copy);
        } else {
            closing->drop_watches();
        }
    }
    for (const auto& queue : queues) {
        std::lock_guard lock(queue->mutex);
        queue->forget_fd(fd);
    }
}

int darwin_close(int fd) {
    forget_descriptor(fd);
    return host_call([&] { return ::close(fd); });
}

}  // namespace

void share_kqueue(int fd, int copy) {
    Registry& r = registry();
    if (copy < 0 || r.count.load(std::memory_order_acquire) == 0) return;
    std::lock_guard lock(r.mutex);
    const auto it = r.queues.find(fd);
    if (it == r.queues.end()) return;
    const std::shared_ptr<Kqueue> queue = it->second;
    r.queues.insert_or_assign(copy, queue);
    r.count.store(r.queues.size(), std::memory_order_release);
}

}  // namespace nightcap::darwin

namespace nightcap::darwin {
namespace {

// Named semaphores. Darwin's sem_t* is opaque to callers, so the host's
// pointer is handed out as it is; only SEM_FAILED differs ((sem_t*)-1).
sem_t* const kSemFailed = reinterpret_cast<sem_t*>(-1);
constexpr std::size_t kSemNameMax = 31;  // Darwin's PSEMNAMLEN

sem_t* darwin_sem_open(const char* name, int oflag, unsigned mode, unsigned value) {
    if (name == nullptr) return darwin_error(abi::DARWIN_EINVAL), kSemFailed;
    if (std::strlen(name) > kSemNameMax) return darwin_error(abi::DARWIN_ENAMETOOLONG), kSemFailed;
    const int host = generated::open_to_host(oflag & (abi::DARWIN_O_CREAT | abi::DARWIN_O_EXCL));
    errno = 0;
    sem_t* sem = (host & O_CREAT) ? ::sem_open(name, host, static_cast<mode_t>(mode), value) : ::sem_open(name, host);
    if (sem == SEM_FAILED) {
        store_host_errno();
        return kSemFailed;
    }
    return sem;
}

constexpr std::size_t kShmNameMax = 31;  // Darwin's PSHMNAMLEN

int darwin_shm_open(const char* name, int oflag, unsigned mode) {
    if (name == nullptr) return darwin_error(abi::DARWIN_EINVAL);
    if (std::strlen(name) > kShmNameMax) return darwin_error(abi::DARWIN_ENAMETOOLONG);
    return host_call([&] { return ::shm_open(name, host_open_flags(oflag), static_cast<mode_t>(mode)); });
}

int darwin_shm_unlink(const char* name) {
    if (name == nullptr) return darwin_error(abi::DARWIN_EINVAL);
    if (std::strlen(name) > kShmNameMax) return darwin_error(abi::DARWIN_ENAMETOOLONG);
    return host_call([&] { return ::shm_unlink(name); });
}

template <int (*F)(sem_t*)>
int sem_call(sem_t* sem) {
    // Darwin's kernel reads the pointer as a descriptor.
    if (sem == nullptr || sem == kSemFailed) return darwin_error(abi::DARWIN_EBADF);
    return host_call([&] { return F(sem); });
}

// termios. Bits a mapper can't name keep their host value across a set.
constexpr std::uint32_t low(std::uint64_t value) { return static_cast<std::uint32_t>(value); }
constexpr int as_int(std::uint64_t value) { return static_cast<int>(low(value)); }
constexpr tcflag_t as_flag(int value) { return static_cast<tcflag_t>(value); }

void termios_to_darwin(const ::termios& host, abi::termios* out) {
    abi::termios d{};
    d.c_iflag = low(static_cast<std::uint64_t>(generated::termios_iflag_to_darwin(static_cast<int>(host.c_iflag))));
    d.c_oflag = low(static_cast<std::uint64_t>(generated::termios_oflag_to_darwin(static_cast<int>(host.c_oflag))));
    d.c_cflag = low(static_cast<std::uint64_t>(
        generated::termios_cflag_to_darwin(static_cast<int>(host.c_cflag)) |
        generated::termios_csize_to_darwin(static_cast<int>(host.c_cflag & CSIZE), abi::DARWIN_CS8)));
    d.c_lflag = low(static_cast<std::uint64_t>(generated::termios_lflag_to_darwin(static_cast<int>(host.c_lflag))));
    if (host.c_lflag & NOFLSH) d.c_lflag |= abi::DARWIN_NOFLSH;
    for (int i = 0; i < abi::DARWIN_NCCS; ++i) {
        const int h = generated::termios_cc_to_host(i, -1);
        d.c_cc[i] = h >= 0 && h < NCCS ? host.c_cc[h] : static_cast<std::uint8_t>(abi::DARWIN__POSIX_VDISABLE);
    }
    d.c_ispeed = ::cfgetibaud(&host);
    d.c_ospeed = ::cfgetobaud(&host);
    *out = d;
}

// soft (TCSASOFT) keeps the host's c_cflag and speeds.
bool termios_to_host(const abi::termios& d, ::termios& host, bool soft) {
    const auto merge = [](tcflag_t current, int known, int value) {
        return (current & ~as_flag(known)) | as_flag(value);
    };
    host.c_iflag =
        merge(host.c_iflag, generated::termios_iflag_to_host(-1), generated::termios_iflag_to_host(as_int(d.c_iflag)));
    host.c_oflag =
        merge(host.c_oflag, generated::termios_oflag_to_host(-1), generated::termios_oflag_to_host(as_int(d.c_oflag)));
    host.c_lflag =
        merge(host.c_lflag, generated::termios_lflag_to_host(-1) | NOFLSH,
              generated::termios_lflag_to_host(as_int(d.c_lflag)) | ((d.c_lflag & abi::DARWIN_NOFLSH) ? NOFLSH : 0));
    for (int i = 0; i < abi::DARWIN_NCCS; ++i) {
        const int h = generated::termios_cc_to_host(i, -1);
        if (h >= 0 && h < NCCS) host.c_cc[h] = d.c_cc[i];
    }
    if (soft) return true;
    const int size = generated::termios_csize_to_host(as_int(d.c_cflag & abi::DARWIN_CSIZE), CS8);
    host.c_cflag = merge(host.c_cflag, generated::termios_cflag_to_host(-1) | static_cast<int>(CSIZE),
                         generated::termios_cflag_to_host(as_int(d.c_cflag)) | size);
    if (d.c_ispeed > UINT32_MAX || d.c_ospeed > UINT32_MAX) return false;
    return ::cfsetobaud(&host, static_cast<baud_t>(d.c_ospeed)) == 0 &&
           ::cfsetibaud(&host, static_cast<baud_t>(d.c_ispeed)) == 0;
}

int darwin_tcgetattr(int fd, abi::termios* out) {
    ::termios host{};
    if (host_call([&] { return ::tcgetattr(fd, &host); }) != 0) return -1;
    termios_to_darwin(host, out);
    return 0;
}

int darwin_tcsetattr(int fd, int action, const abi::termios* in) {
    const bool soft = (action & abi::DARWIN_TCSASOFT) != 0;
    const int host_action = generated::termios_action_to_host(action & ~abi::DARWIN_TCSASOFT, -1);
    if (host_action < 0 || in == nullptr) return darwin_error(abi::DARWIN_EINVAL);
    ::termios host{};
    if (host_call([&] { return ::tcgetattr(fd, &host); }) != 0) return -1;
    if (!termios_to_host(*in, host, soft)) return darwin_error(abi::DARWIN_EINVAL);
    return host_call([&] { return ::tcsetattr(fd, host_action, &host); });
}

// BSD cfmakeraw, on Darwin's layout; no descriptor involved.
void darwin_cfmakeraw(abi::termios* t) {
    t->c_iflag &=
        ~static_cast<std::uint64_t>(abi::DARWIN_IMAXBEL | abi::DARWIN_IXOFF | abi::DARWIN_INPCK | abi::DARWIN_BRKINT |
                                    abi::DARWIN_PARMRK | abi::DARWIN_ISTRIP | abi::DARWIN_INLCR | abi::DARWIN_IGNCR |
                                    abi::DARWIN_ICRNL | abi::DARWIN_IXON | abi::DARWIN_IGNPAR);
    t->c_iflag |= abi::DARWIN_IGNBRK;
    t->c_oflag &= ~static_cast<std::uint64_t>(abi::DARWIN_OPOST);
    t->c_lflag &= ~(static_cast<std::uint64_t>(abi::DARWIN_ECHO | abi::DARWIN_ECHOE | abi::DARWIN_ECHOK |
                                               abi::DARWIN_ECHONL | abi::DARWIN_ICANON | abi::DARWIN_ISIG |
                                               abi::DARWIN_IEXTEN | abi::DARWIN_TOSTOP | abi::DARWIN_PENDIN) |
                    abi::DARWIN_NOFLSH);
    t->c_cflag &= ~static_cast<std::uint64_t>(abi::DARWIN_CSIZE | abi::DARWIN_PARENB);
    t->c_cflag |= static_cast<std::uint64_t>(abi::DARWIN_CS8 | abi::DARWIN_CREAD);
    t->c_cc[abi::DARWIN_VMIN] = 1;
    t->c_cc[abi::DARWIN_VTIME] = 0;
}

// Host sendfile can raise SIGPIPE, which Darwin code that set SO_NOSIGPIPE
// never expects; it is held back and dropped, and the call fails with EPIPE.
class SigpipeHold {
public:
    SigpipeHold() {
        sigemptyset(&pipe_);
        sigaddset(&pipe_, SIGPIPE);
        pthread_sigmask(SIG_BLOCK, &pipe_, &saved_);
        sigset_t pending;
        sigpending(&pending);
        was_pending_ = sigismember(&pending, SIGPIPE) == 1;
    }
    ~SigpipeHold() {
        sigset_t pending;
        sigpending(&pending);
        if (!was_pending_ && sigismember(&pending, SIGPIPE) == 1) {
            const timespec zero{};
            ::sigtimedwait(&pipe_, nullptr, &zero);
        }
        pthread_sigmask(SIG_SETMASK, &saved_, nullptr);
    }
    SigpipeHold(const SigpipeHold&) = delete;
    SigpipeHold& operator=(const SigpipeHold&) = delete;

private:
    sigset_t pipe_;
    sigset_t saved_;
    bool was_pending_ = false;
};

int send_all(int s, const ::iovec* iov, int count, off_t& sent) {
    if (iov == nullptr || count <= 0) return 0;
    std::vector<::iovec> rest(iov, iov + count);
    std::size_t first = 0;
    while (first < rest.size()) {
        ::msghdr message{};
        message.msg_iov = rest.data() + first;
        message.msg_iovlen = rest.size() - first;
        const ssize_t n = ::sendmsg(s, &message, MSG_NOSIGNAL);
        if (n < 0) return errno;
        sent += n;
        auto left = static_cast<std::size_t>(n);
        while (first < rest.size() && left >= rest[first].iov_len) left -= rest[first++].iov_len;
        if (first < rest.size()) {
            rest[first].iov_base = static_cast<char*>(rest[first].iov_base) + left;
            rest[first].iov_len -= left;
        }
    }
    return 0;
}

std::size_t iov_bytes(const ::iovec* iov, int count) {
    std::size_t total = 0;
    for (int i = 0; iov != nullptr && i < count; ++i) total += iov[i].iov_len;
    return total;
}

// Darwin: *len is the file bytes plus headers to send (0: to the end of the
// file) and comes back as all bytes sent, trailers included.
int darwin_sendfile(int fd, int s, off_t offset, off_t* len, const abi::sf_hdtr* hdtr, int) {
    if (len == nullptr || offset < 0) return darwin_error(abi::DARWIN_EINVAL);
    struct stat st{};
    if (::fstat(fd, &st) != 0) return darwin_error(abi::DARWIN_EBADF);
    if (!S_ISREG(st.st_mode)) return darwin_error(abi::DARWIN_ENOTSUP);
    if (::fstat(s, &st) != 0) return darwin_error(abi::DARWIN_EBADF);
    if (!S_ISSOCK(st.st_mode)) return darwin_error(abi::DARWIN_ENOTSOCK);
    const auto* headers = hdtr != nullptr ? static_cast<const ::iovec*>(hdtr->headers) : nullptr;
    const auto* trailers = hdtr != nullptr ? static_cast<const ::iovec*>(hdtr->trailers) : nullptr;
    const int header_count = hdtr != nullptr ? hdtr->hdr_cnt : 0;
    const int trailer_count = hdtr != nullptr ? hdtr->trl_cnt : 0;
    const off_t wanted = *len;
    off_t sent = 0;
    int error = send_all(s, headers, header_count, sent);
    if (error == 0) {
        const auto header_bytes = static_cast<off_t>(iov_bytes(headers, header_count));
        const bool to_end = wanted == 0;
        off_t left = to_end ? 0 : std::max<off_t>(0, wanted - header_bytes);
        off_t at = offset;
        SigpipeHold hold;
        while (to_end || left > 0) {
            const std::size_t chunk = to_end ? std::size_t{1} << 30 : static_cast<std::size_t>(left);
            const ssize_t n = ::sendfile(s, fd, &at, chunk);
            if (n < 0) {
                error = errno;
                break;
            }
            if (n == 0) break;
            sent += n;
            if (!to_end) left -= n;
        }
    }
    if (error == 0) error = send_all(s, trailers, trailer_count, sent);
    *len = sent;
    return error == 0 ? 0 : darwin_error(to_darwin_errno(error));
}

// Darwin's sockaddr starts with a length byte; the family moves to two bytes.
bool host_address(const void* address, socklen_t length, sockaddr_storage& out) {
    if (address == nullptr || length < 2 || length > sizeof out) return darwin_error(abi::DARWIN_EINVAL), false;
    const auto* bytes = static_cast<const std::uint8_t*>(address);
    const int family = generated::af_to_host(bytes[1], -1);
    if (family < 0) return darwin_error(abi::DARWIN_EAFNOSUPPORT), false;
    if ((family == AF_INET || family == AF_INET6) && network_denied()) return darwin_error(abi::DARWIN_EPERM), false;
    out = {};
    std::memcpy(reinterpret_cast<std::uint8_t*>(&out) + 2, bytes + 2, length - 2);
    out.ss_family = static_cast<sa_family_t>(family);
    return true;
}

// CONNECT_RESUME_ON_READ_WRITE is TCP Fast Open, which Linux spells
// TCP_FASTOPEN_CONNECT; the data flags are hints. Data in iov goes out with
// the SYN where the host allows.
int darwin_connectx(int s, const abi::sa_endpoints* endpoints, std::uint32_t associd, unsigned flags,
                    const ::iovec* iov, unsigned iovcnt, std::size_t* len, std::uint32_t* connid) {
    if (endpoints == nullptr || endpoints->sae_dstaddr == nullptr) return darwin_error(abi::DARWIN_EINVAL);
    if (associd != abi::DARWIN_SAE_ASSOCID_ANY) return darwin_error(abi::DARWIN_EINVAL);
    if (endpoints->sae_srcif != 0) {
        const int index = static_cast<int>(endpoints->sae_srcif);
        if (host_call([&] { return ::setsockopt(s, SOL_SOCKET, SO_BINDTOIFINDEX, &index, sizeof index); }) != 0) {
            return -1;
        }
    }
    sockaddr_storage address{};
    if (endpoints->sae_srcaddr != nullptr) {
        if (!host_address(endpoints->sae_srcaddr, endpoints->sae_srcaddrlen, address)) return -1;
        const socklen_t length = endpoints->sae_srcaddrlen;
        if (host_call([&] { return ::bind(s, reinterpret_cast<const sockaddr*>(&address), length); }) != 0) return -1;
    }
    if (!host_address(endpoints->sae_dstaddr, endpoints->sae_dstaddrlen, address)) return -1;
    const socklen_t length = endpoints->sae_dstaddrlen;
    int type = 0;
    socklen_t type_length = sizeof type;
    const bool stream = ::getsockopt(s, SOL_SOCKET, SO_TYPE, &type, &type_length) == 0 && type == SOCK_STREAM;
    if (stream && (flags & abi::DARWIN_CONNECT_RESUME_ON_READ_WRITE)) {
        const int one = 1;
        ::setsockopt(s, IPPROTO_TCP, TCP_FASTOPEN_CONNECT, &one, sizeof one);
    }
    if (iov != nullptr && iovcnt > 0) {
        ::msghdr message{};
        message.msg_iov = const_cast<::iovec*>(iov);
        message.msg_iovlen = iovcnt;
        ssize_t sent;
        if (stream) {
            message.msg_name = &address;
            message.msg_namelen = length;
            sent = host_call([&] { return ::sendmsg(s, &message, MSG_FASTOPEN | MSG_NOSIGNAL); });
        } else {
            if (host_call([&] { return ::connect(s, reinterpret_cast<const sockaddr*>(&address), length); }) != 0)
                return -1;
            sent = host_call([&] { return ::sendmsg(s, &message, MSG_NOSIGNAL); });
        }
        if (sent < 0) return -1;
        if (len != nullptr) *len = static_cast<std::size_t>(sent);
    } else {
        if (host_call([&] { return ::connect(s, reinterpret_cast<const sockaddr*>(&address), length); }) != 0)
            return -1;
        if (len != nullptr) *len = 0;
    }
    if (connid != nullptr) *connid = 1;
    return 0;
}

}  // namespace

void register_event(loader::HostLibrary& library) {
    define(library, "_kqueue", &darwin_kqueue);
    define(library, "_kevent", &darwin_kevent);
    // close drops kqueue state; file.cc leaves both names to this file.
    define(library, "_close", &darwin_close);
    define(library, "_close$NOCANCEL", &darwin_close);

    define(library, "_sem_open", &darwin_sem_open);
    define(library, "_sem_close", &sem_call<&::sem_close>);
    define(library, "_sem_post", &sem_call<&::sem_post>);
    define(library, "_sem_wait", &sem_call<&::sem_wait>);
    define(library, "_shm_open", &darwin_shm_open);
    define(library, "_shm_unlink", &darwin_shm_unlink);

    define(library, "_tcgetattr", &darwin_tcgetattr);
    define(library, "_tcsetattr", &darwin_tcsetattr);
    define(library, "_cfmakeraw", &darwin_cfmakeraw);

    define(library, "_sendfile", &darwin_sendfile);
    define(library, "_connectx", &darwin_connectx);
}

}  // namespace nightcap::darwin
