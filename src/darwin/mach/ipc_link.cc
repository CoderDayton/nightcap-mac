// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ipc_link.h"

#include <poll.h>
#include <pthread.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>

#include "generated/abi.h"
#include "ipc_watch.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin::ipc::link {
namespace {

constexpr auto kReplyWait = std::chrono::seconds(10);
constexpr auto kRestoreWait = std::chrono::seconds(30);
constexpr auto kRestorePause = std::chrono::milliseconds(20);
constexpr auto kLongestPause = std::chrono::milliseconds(1000);
constexpr auto kSteady = std::chrono::seconds(5);  // a hub that lasts less makes the next restart wait longer
constexpr std::size_t kIdsPerHello = 1000;         // its lists have to fit wire::kInline

struct State {
    std::string dir;
    bool child = false;
    std::mutex reading;  // held from taking a datagram off fd until it is applied; before write
    std::mutex write;    // also guards fd
    int fd = -1;
    std::mutex replies;
    std::condition_variable answered;
    std::unordered_map<std::uint32_t, std::optional<Reply>> pending;
    std::uint32_t next = 0;
    std::uint32_t losses = 0;  // changes with write and replies both held
    MachSessionRestorer restore = nullptr;
    bool restoring = false;
    std::vector<wire::Datagram> backlog;
    std::chrono::milliseconds pause{0};                    // with restoring: one reader restores at a time
    std::unordered_map<std::string, std::uint64_t> names;  // with space().mutex
};

State& state() {
    static auto* value = new State;
    return *value;
}

using Lock = std::unique_lock<std::mutex>;

// losses: how many hubs were lost before the one this goes to.
bool post(wire::Datagram datagram, std::uint32_t* losses = nullptr);

void post_packet(const wire::Packet& packet) {
    if (std::optional<wire::Datagram> datagram = wire::pack(packet)) post(std::move(*datagram));
}

std::shared_ptr<Port> known(std::uint64_t id) {
    const auto it = space().by_global.find(id);
    return it == space().by_global.end() ? nullptr : it->second.lock();
}

// The top process is gone, and the hub with it: as xnu does when the other end's task dies.
void hub_gone() {
    Lock lock(space().mutex);
    std::vector<std::shared_ptr<Port>> ports;
    for (const auto& [id, weak] : space().by_global) {
        if (std::shared_ptr<Port> port = weak.lock(); port && !port->dead) ports.push_back(std::move(port));
    }
    for (const std::shared_ptr<Port>& port : ports) {
        if (port->remote) {
            mark_dead(port);
        } else if (port->remote_refs != 0) {
            port->srights -= std::min(port->srights, port->remote_refs);
            port->remote_refs = 0;
            check_no_senders(port);
        }
    }
}

void fail_pending() {
    Lock lock(state().replies);
    for (auto& [id, reply] : state().pending) {
        if (!reply) reply = Reply{abi::DARWIN_MACH_SEND_INVALID_DEST, 0};
    }
    state().answered.notify_all();
}

void handle(const wire::Datagram& datagram) {
    const std::optional<wire::Packet> packet = wire::unpack(datagram, true);
    if (!packet) return;
    if (packet->kind == wire::Kind::kReply) {
        answer(*packet);
    } else {
        Lock lock(space().mutex);
        apply(*packet);
    }
}

// Needs space().mutex. All a new hub has to know of this process.
std::vector<wire::Datagram> introduction() {
    std::vector<std::shared_ptr<Port>> ports;
    for (const auto& [id, weak] : space().by_global) {
        if (std::shared_ptr<Port> port = weak.lock(); port && !port->dead) ports.push_back(std::move(port));
    }
    std::vector<wire::Datagram> out;
    wire::Packet packet;
    packet.kind = wire::Kind::kHello;
    const auto flush = [&] {
        if (std::optional<wire::Datagram> datagram = wire::pack(packet)) out.push_back(std::move(*datagram));
        packet = {};
        packet.kind = wire::Kind::kHello;
    };
    for (const std::shared_ptr<Port>& port : ports) {
        if (!port->remote) {
            packet.moved.push_back(port->id);
            packet.kept.push_back(port->remote_refs);
            if (port->destroyed) packet.watch.insert(packet.watch.end(), {port->id, export_port(port->destroyed)});
        } else if (port->counted) {
            packet.sent.push_back(port->id);
        }
        if (packet.moved.size() + packet.sent.size() == kIdsPerHello) flush();
    }
    flush();
    for (const auto& [name, id] : state().names) {
        const std::shared_ptr<Port> port = known(id);
        if (port ? port->dead : !space().moved_away.contains(id)) continue;
        packet.name = name;
        packet.id = id;
        flush();
    }
    return out;
}

void restore(const std::vector<wire::Datagram>& hello);

// Waits outside the reading lock, so catch_up can take what has arrived.
void read_hub(int fd) {
    const auto since = std::chrono::steady_clock::now();
    for (;;) {
        pollfd waiting{fd, POLLIN, 0};
        if (::poll(&waiting, 1, -1) < 0) {
            if (errno == EINTR) continue;
            break;
        }
        Lock reading(state().reading);
        std::optional<wire::Datagram> datagram = wire::receive(fd, false);
        if (!datagram) {
            // A reset comes once, ahead of what the hub had already sent.
            if (errno == EAGAIN || errno == EMSGSIZE || errno == ECONNRESET) continue;
            break;
        }
        handle(*datagram);
    }
    std::vector<wire::Datagram> hello;
    bool restoring;
    {
        Lock reading(state().reading);
        Lock ports(space().mutex);
        Lock lock(state().write);
        if (state().fd == fd) state().fd = -1;
        ::close(fd);
        restoring = state().restoring = state().restore != nullptr;
        // What's sent from here on is in the backlog, which the new hub gets after this.
        if (restoring) {
            hello = introduction();
            Lock replies(state().replies);
            ++state().losses;
        }
        const bool steady = std::chrono::steady_clock::now() - since >= kSteady;
        state().pause =
            steady ? std::chrono::milliseconds(0) : std::clamp(state().pause * 2, kRestorePause, kLongestPause);
    }
    if (restoring) {
        state().answered.notify_all();
        restore(hello);
        return;
    }
    fail_pending();
    hub_gone();
}

// -1 and errno if it can't.
int open_socket(int type) {
    const std::string path = state().dir + "/mach.sock";
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (state().dir.empty() || path.size() >= sizeof address.sun_path) {
        errno = EINVAL;
        return -1;
    }
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    const int fd = ::socket(AF_UNIX, type | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) {
        const int error = errno;
        ::close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

// Needs state().write.
void use_socket(int fd) {
    state().fd = fd;
    std::thread(read_hub, fd).detach();
}

// Needs state().write.
bool connect_locked() {
    if (state().fd >= 0 || state().restoring) return true;
    const int fd = open_socket(SOCK_SEQPACKET);
    if (fd < 0) return false;
    use_socket(fd);
    return true;
}

void restore(const std::vector<wire::Datagram>& hello) {
    const auto send_all = [](int fd, const std::vector<wire::Datagram>& datagrams) {
        return std::ranges::all_of(datagrams, [&](const auto& datagram) {
            return wire::send(fd, datagram, true) || (errno != EPIPE && errno != ECONNRESET && errno != ENOTCONN);
        });
    };
    const auto until = std::chrono::steady_clock::now() + kRestoreWait;
    std::this_thread::sleep_for(state().pause);
    auto pause = kRestorePause;
    while (std::chrono::steady_clock::now() < until) {
        if (const int fd = open_socket(SOCK_SEQPACKET); fd >= 0) {
            Lock lock(state().write);
            if (send_all(fd, hello) && send_all(fd, state().backlog)) {
                state().backlog.clear();
                state().restoring = false;
                use_socket(fd);
                return;
            }
            ::close(fd);
        } else if (!state().restore()) {
            break;
        }
        std::this_thread::sleep_for(pause);
        pause = std::min(pause * 2, kLongestPause);
    }
    {
        Lock lock(state().write);
        state().backlog.clear();
        state().restoring = false;
    }
    fail_pending();
    hub_gone();
}

bool post(wire::Datagram datagram, std::uint32_t* losses) {
    if (!state().child) {
        hub::route(std::move(datagram), ::getpid());
        return true;
    }
    Lock lock(state().write);
    if (losses != nullptr) *losses = state().losses;
    if (!connect_locked()) return false;
    if (state().restoring) {
        state().backlog.push_back(std::move(datagram));
        return true;
    }
    return wire::send(state().fd, datagram, true);
}

Reply request(wire::Packet packet) {
    std::uint32_t id;
    {
        Lock lock(state().replies);
        id = ++state().next;
        state().pending[id];
    }
    packet.request = id;
    const auto until = std::chrono::steady_clock::now() + kReplyWait;
    Lock lock(state().replies);
    while (std::chrono::steady_clock::now() < until) {
        std::uint32_t losses = 0;
        lock.unlock();
        std::optional<wire::Datagram> datagram = wire::pack(packet);
        const bool packed = datagram.has_value();
        const bool sent = packed && post(std::move(*datagram), &losses);
        const bool again = !sent && packed && state().restore != nullptr && state().restore();
        if (again) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        lock.lock();
        if (again) continue;
        if (sent) {
            state().answered.wait_until(lock, until,
                                        [&] { return state().pending[id].has_value() || state().losses != losses; });
        }
        if (!sent || state().pending[id].has_value()) break;
    }
    const Reply reply = state().pending[id].value_or(Reply{abi::DARWIN_MACH_SEND_INVALID_DEST, 0});
    state().pending.erase(id);
    return reply;
}

void before_fork() {
    // So a helper the forked child spawns, as Crashpad's does, finds a hub in the real top process.
    start_hub();
    state().reading.lock();
    space().mutex.lock();
    hub::lock_for_fork();
    state().write.lock();
    state().replies.lock();
}

void after_fork_parent() {
    state().replies.unlock();
    state().write.unlock();
    hub::unlock_after_fork(false);
    space().mutex.unlock();
    state().reading.unlock();
}

void after_fork_child() {
    state().replies.unlock();
    state().write.unlock();
    hub::unlock_after_fork(true);
    space().mutex.unlock();
    state().reading.unlock();
    if (state().fd >= 0) ::close(state().fd);
    state().fd = -1;
    state().pending.clear();
    // The ports are its parent's to tell of.
    state().restore = nullptr;
    state().restoring = false;
    state().backlog.clear();
    state().names.clear();
    if (!state().dir.empty()) state().child = true;
    for (const auto& [id, weak] : space().by_global) {
        if (const std::shared_ptr<Port> port = weak.lock()) port->counted = false;
    }
}

}  // namespace

void release_home(std::uint64_t id, std::uint32_t count) {
    wire::Packet packet;
    packet.kind = wire::Kind::kRelease;
    packet.id = id;
    packet.code = static_cast<std::int32_t>(count);
    post_packet(packet);
}

void watch_destroyed(std::uint64_t id, std::uint64_t notify) {
    wire::Packet packet;
    packet.kind = wire::Kind::kWatchDestroyed;
    packet.id = id;
    packet.other = notify;
    post_packet(packet);
}

void port_died(std::uint64_t id) {
    wire::Packet packet;
    packet.kind = wire::Kind::kDead;
    packet.id = id;
    post_packet(packet);
}

void catch_up() {
    if (!state().child) return;
    Lock reading(state().reading);
    int fd;
    {
        Lock lock(state().write);
        fd = state().fd;
    }
    if (fd < 0) return;
    while (std::optional<wire::Datagram> datagram = wire::receive(fd, false)) handle(*datagram);
}

void answer(const wire::Packet& packet) {
    Lock lock(state().replies);
    if (const auto it = state().pending.find(packet.request); it != state().pending.end()) {
        it->second = Reply{packet.code, packet.id};
    }
    state().answered.notify_all();
}

void apply(const wire::Packet& packet) {
    if (packet.kind == wire::Kind::kMessage) {
        wire::from_packet(packet);
        return;
    }
    if (packet.kind == wire::Kind::kTrace) {
        wire::Packet done = packet;
        done.kind = wire::Kind::kTraced;
        done.code =
            ::prctl(PR_SET_PTRACER, static_cast<pid_t>(packet.other), 0, 0, 0) == 0 ? 0 : abi::DARWIN_KERN_FAILURE;
        post_packet(done);
        return;
    }
    const std::shared_ptr<Port> port = known(packet.id);
    if (!port || port->dead) return;
    switch (packet.kind) {
    case wire::Kind::kRelease:
    case wire::Kind::kRetain: {
        if (port->remote) {
            // It moved on after the hub routed this; the hub sends it to the new home.
            wire::Packet again = packet;
            again.request = kForwarded;
            post_packet(again);
            return;
        }
        const auto count = static_cast<std::uint32_t>(packet.code);
        if (packet.kind == wire::Kind::kRetain) {
            port->srights += count;
            port->remote_refs += count;
            return;
        }
        port->srights -= std::min(port->srights, count);
        port->remote_refs -= std::min(port->remote_refs, count);
        check_no_senders(port);
        return;
    }
    case wire::Kind::kDead:
        if (port->remote) mark_dead(port);
        return;
    default: return;
    }
}

void configure(std::string instance_dir, bool child) {
    state().dir = std::move(instance_dir);
    state().child = child;
    static const int registered = ::pthread_atfork(before_fork, after_fork_parent, after_fork_child);
    (void)registered;
}

const std::string& instance_dir() { return state().dir; }

void start_hub() {
    if (state().child || state().dir.empty()) return;
    hub::start(state().dir + "/mach.sock");
}

bool ready() {
    if (!state().child) return true;
    // A forked child, or one whose link dropped, has proxies but no connection yet.
    Lock lock(state().write);
    return connect_locked();
}

void forward(const std::shared_ptr<Port>& port, std::unique_ptr<Message> message) {
    const wire::Packet packet = wire::to_packet(port, *message);
    if (std::optional<wire::Datagram> datagram = wire::pack(packet)) post(std::move(*datagram));
}

Reply check_in(const std::string& name, std::uint64_t id) {
    if (!state().child) {
        Lock lock(space().mutex);
        return hub::check_in(name, id);
    }
    wire::Packet packet;
    packet.kind = wire::Kind::kCheckIn;
    packet.name = name;
    packet.id = id;
    std::optional<std::uint64_t> before;
    {
        // First, so a hub lost in between is still told.
        Lock lock(space().mutex);
        std::uint64_t& noted = state().names.try_emplace(name, 0).first->second;
        if (noted != 0) before = noted;
        noted = id;
    }
    const Reply reply = request(std::move(packet));
    if (reply.code != 0) {
        Lock lock(space().mutex);
        if (const auto it = state().names.find(name); it != state().names.end() && it->second == id) {
            if (before) {
                it->second = *before;  // this process has the name already
            } else {
                state().names.erase(it);
            }
        }
    }
    return reply;
}

bool ask_to_trace(pid_t pid) {
    wire::Packet packet;
    packet.kind = wire::Kind::kTrace;
    packet.id = static_cast<std::uint64_t>(pid);
    return request(std::move(packet)).code == 0;
}

Reply look_up(const std::string& name) {
    if (!state().child) {
        Lock lock(space().mutex);
        return hub::look_up(name, ::getpid());
    }
    wire::Packet packet;
    packet.kind = wire::Kind::kLookUp;
    packet.name = name;
    return request(std::move(packet));
}

}  // namespace nightcap::darwin::ipc::link

namespace nightcap::darwin {

void set_mach_session(const std::filesystem::path& instance_dir, bool child) {
    ipc::link::configure(instance_dir.string(), child);
}

bool host_mach_session(const std::filesystem::path& instance_dir, bool restored) {
    set_mach_session(instance_dir, false);
    return ipc::hub::start((instance_dir / "mach.sock").string(), restored);
}

bool mach_session_serving() { return ipc::hub::serving(); }

bool mach_session_answers() {
    // A socket of another type is refused before the hub sees it. A connection would end this process's other one.
    const int fd = ipc::link::open_socket(SOCK_STREAM);
    if (fd >= 0) ::close(fd);
    return fd >= 0 || (errno != ECONNREFUSED && errno != ENOENT);
}

void set_mach_session_restorer(MachSessionRestorer restorer) {
    ipc::link::state().restore = restorer;
    ipc::link::ready();  // connected, so the loss is noticed when it happens
}

}  // namespace nightcap::darwin
