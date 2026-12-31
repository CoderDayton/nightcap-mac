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
};

State& state() {
    static auto* value = new State;
    return *value;
}

using Lock = std::unique_lock<std::mutex>;

bool post(wire::Datagram datagram);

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

// Waits outside the reading lock, so catch_up can take what has arrived.
void read_hub(int fd) {
    for (;;) {
        pollfd waiting{fd, POLLIN, 0};
        if (::poll(&waiting, 1, -1) < 0) {
            if (errno == EINTR) continue;
            break;
        }
        Lock reading(state().reading);
        std::optional<wire::Datagram> datagram = wire::receive(fd, false);
        if (!datagram) {
            if (errno == EAGAIN || errno == EMSGSIZE) continue;
            break;
        }
        handle(*datagram);
    }
    {
        Lock reading(state().reading);
        Lock lock(state().write);
        if (state().fd == fd) state().fd = -1;
        ::close(fd);
    }
    fail_pending();
    hub_gone();
}

// Needs state().write.
bool connect_locked() {
    if (state().fd >= 0) return true;
    if (state().dir.empty()) return false;
    const std::string path = state().dir + "/mach.sock";
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.size() >= sizeof address.sun_path) return false;
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    const int fd = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) {
        ::close(fd);
        return false;
    }
    state().fd = fd;
    std::thread(read_hub, fd).detach();
    return true;
}

bool post(wire::Datagram datagram) {
    if (!state().child) {
        hub::route(std::move(datagram), ::getpid());
        return true;
    }
    Lock lock(state().write);
    return connect_locked() && wire::send(state().fd, datagram, true);
}

Reply request(wire::Packet packet) {
    std::uint32_t id;
    {
        Lock lock(state().replies);
        id = ++state().next;
        state().pending[id];
    }
    packet.request = id;
    std::optional<wire::Datagram> datagram = wire::pack(packet);
    const bool sent = datagram && post(std::move(*datagram));
    Lock lock(state().replies);
    if (sent) state().answered.wait_for(lock, kReplyWait, [&] { return state().pending[id].has_value(); });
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
    return request(std::move(packet));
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

bool host_mach_session(const std::filesystem::path& instance_dir) {
    set_mach_session(instance_dir, false);
    return ipc::hub::start((instance_dir / "mach.sock").string());
}

}  // namespace nightcap::darwin
