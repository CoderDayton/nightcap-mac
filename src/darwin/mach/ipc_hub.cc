// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// The hub, in the top process: bootstrap names, where each moved receive right
// lives, and one non-blocking connection per helper, served by one epoll thread.

#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "generated/abi.h"
#include "ipc_link.h"

namespace nightcap::darwin::ipc::hub {
namespace {

struct Peer {
    int fd = -1;
    std::deque<wire::Datagram> out;
    bool watching_out = false;
};

using Clock = std::chrono::steady_clock;

// The processes of a hub that died come back one by one. Until all have, every other frame waits, in order.
struct Gathering {
    static constexpr std::chrono::milliseconds kQuiet{300}, kLongest{3000}, kCheck{50};
    struct Waiting {
        wire::Datagram datagram;
        int fd;
        pid_t pid;
        bool closed;
    };
    bool on = false;
    Clock::time_point started, last;
    std::unordered_map<std::uint64_t, std::uint32_t> homed;  // receive rights, with their home's count of holders
    std::vector<std::pair<std::uint64_t, pid_t>> held;
    std::vector<std::uint64_t> named;
    std::deque<Waiting> waiting;
};

struct Hub {
    std::mutex mutex;
    Gathering gathering;
    std::unordered_set<std::uint64_t> settled;
    std::atomic<unsigned> asked{0}, answered{0};
    bool running = false;
    int listener = -1, epoll = -1, wake = -1;
    std::map<std::string, std::uint64_t> names;
    std::unordered_map<std::uint64_t, pid_t> home;
    // Per port, the processes other than its home that hold send rights to it, with their counts there.
    std::unordered_map<std::uint64_t, std::unordered_map<pid_t, std::uint32_t>> holders;
    std::unordered_map<std::uint64_t, std::uint64_t> destroyed;  // port id to its PORT_DESTROYED notify port
    // Per process, the other processes whose task ports it has received: those it may pass on, and trace.
    std::unordered_map<pid_t, std::unordered_set<pid_t>> tasks_held;
    std::unordered_map<pid_t, Peer> peers;
    std::unordered_map<int, pid_t> by_fd;
    std::deque<wire::Datagram> inbox;
};

Hub& state() {
    static auto* value = new Hub;
    return *value;
}

using Lock = std::unique_lock<std::mutex>;

bool is_hello(const wire::Datagram& datagram) {
    const std::optional<wire::Packet> packet = wire::unpack(datagram, false);
    return packet && packet->kind == wire::Kind::kHello;
}

pid_t home_of(std::uint64_t id) {
    const auto it = state().home.find(id);
    return it != state().home.end() ? it->second : static_cast<pid_t>(id >> 32);
}

// Needs space().mutex and the hub's.
bool live(std::uint64_t id) {
    const pid_t at = home_of(id);
    if (at != ::getpid()) return state().peers.contains(at);
    const auto it = space().by_global.find(id);
    const std::shared_ptr<Port> port = it == space().by_global.end() ? nullptr : it->second.lock();
    return port && !port->dead && !port->remote;
}

void watch_out(Peer& peer, bool on) {
    if (peer.watching_out == on) return;
    epoll_event event{};
    event.events = EPOLLIN | EPOLLRDHUP | (on ? EPOLLOUT : 0u);
    event.data.fd = peer.fd;
    if (::epoll_ctl(state().epoll, EPOLL_CTL_MOD, peer.fd, &event) == 0) peer.watching_out = on;
}

void flush(Peer& peer) {
    while (!peer.out.empty()) {
        if (wire::send(peer.fd, peer.out.front(), false)) {
            peer.out.pop_front();
            continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            watch_out(peer, true);
            return;
        }
        peer.out.clear();  // gone; its end of stream reaches the hub thread
        break;
    }
    watch_out(peer, false);
}

void send_to(pid_t pid, wire::Datagram datagram) {
    const auto it = state().peers.find(pid);
    if (it == state().peers.end()) return;
    it->second.out.push_back(std::move(datagram));
    flush(it->second);
}

void deliver_here(const wire::Datagram& datagram) {
    const std::optional<wire::Packet> packet = wire::unpack(datagram, true);
    if (!packet) return;
    Lock lock(space().mutex);
    link::apply(*packet);
}

// Needs the hub's mutex. The top process's frames wait in the inbox for the hub thread, in order.
void post_to(pid_t pid, wire::Datagram datagram) {
    if (pid != ::getpid()) {
        send_to(pid, std::move(datagram));
        return;
    }
    state().inbox.push_back(std::move(datagram));
    const std::uint64_t one = 1;
    [[maybe_unused]] const ssize_t written = ::write(state().wake, &one, sizeof one);
}

void post_to(pid_t pid, wire::Kind kind, std::uint64_t id, std::uint32_t count) {
    wire::Packet packet;
    packet.kind = kind;
    packet.id = id;
    packet.code = static_cast<std::int32_t>(count);
    packet.request = link::kForwarded;
    if (std::optional<wire::Datagram> datagram = wire::pack(packet)) post_to(pid, std::move(*datagram));
}

bool reachable(pid_t pid) { return pid == ::getpid() || state().peers.contains(pid); }

// Needs the hub's mutex.
bool holds_task(pid_t holder, pid_t pid) {
    const auto it = state().tasks_held.find(holder);
    return it != state().tasks_held.end() && it->second.contains(pid);
}

// Needs the hub's mutex. The top process's own requests are answered in place.
void reply_to(pid_t pid, std::uint32_t request, Return code) {
    wire::Packet answer;
    answer.kind = wire::Kind::kReply;
    answer.request = request;
    answer.code = code;
    if (pid == ::getpid()) {
        link::answer(answer);
    } else if (std::optional<wire::Datagram> out = wire::pack(answer)) {
        send_to(pid, std::move(*out));
    }
}

void add_holder(std::uint64_t id, pid_t pid, std::uint32_t count) { state().holders[id][pid] += count; }

// Returns how many of count pid held.
std::uint32_t drop_holder(std::uint64_t id, pid_t pid, std::uint32_t count) {
    const auto port = state().holders.find(id);
    if (port == state().holders.end()) return 0;
    const auto holder = port->second.find(pid);
    if (holder == port->second.end()) return 0;
    const std::uint32_t dropped = std::min(holder->second, count);
    holder->second -= dropped;
    if (holder->second == 0) port->second.erase(holder);
    if (port->second.empty()) state().holders.erase(port);
    return dropped;
}

// Sends receive right id to its PORT_DESTROYED requester (mach_port_destroyed_notification_t).
void return_receive(std::uint64_t id, std::uint64_t notify, std::uint32_t srights) {
    wire::Body body;
    body.message.bytes.resize(40);
    const Header header{
        kPortSendOnce | abi::DARWIN_MACH_MSGH_BITS_COMPLEX, 40, 0, 0, 0, abi::DARWIN_MACH_NOTIFY_PORT_DESTROYED};
    std::memcpy(body.message.bytes.data(), &header, sizeof header);
    const std::uint32_t descriptor[4] = {1, 0, 0, kPortReceive << 16};
    std::memcpy(body.message.bytes.data() + sizeof header, descriptor, sizeof descriptor);
    body.message.dest = {RightType::kSendOnce, notify};
    body.message.carried.emplace_back(28, wire::WireRight{RightType::kReceive, id});
    wire::WirePort port;
    port.id = id;
    port.srights = srights;
    port.qlimit = 5;
    body.moved.push_back(std::move(port));
    wire::Packet packet;
    packet.kind = wire::Kind::kMessage;
    packet.id = notify;
    packet.moved = {id};
    packet.body = wire::encode(body);
    if (std::optional<wire::Datagram> datagram = wire::pack(packet)) post_to(home_of(notify), std::move(*datagram));
}

// Needs the hub's mutex. Port id is gone: its holders get dead names.
void kill_port(std::uint64_t id) {
    Hub& hub = state();
    if (const auto it = hub.holders.find(id); it != hub.holders.end()) {
        for (const auto& [pid, count] : it->second) {
            if (reachable(pid)) post_to(pid, wire::Kind::kDead, id, 0);
        }
        hub.holders.erase(it);
    }
    hub.destroyed.erase(id);
    hub.settled.erase(id);
    std::erase_if(hub.names, [&](const auto& entry) { return entry.second == id; });
}

// Needs the hub's mutex. What xnu does when a task dies, for the rights between processes.
void bury(pid_t dead) {
    Hub& hub = state();
    std::vector<std::uint64_t> homed;
    for (const auto& [id, holding] : hub.holders) {
        if (home_of(id) == dead) homed.push_back(id);
    }
    for (const auto& [id, notify] : hub.destroyed) {
        if (home_of(id) == dead && !hub.holders.contains(id)) homed.push_back(id);
    }
    for (const std::uint64_t id : homed) {
        std::unordered_map<pid_t, std::uint32_t> holding;
        if (const auto it = hub.holders.find(id); it != hub.holders.end()) {
            holding = std::move(it->second);
            hub.holders.erase(it);
        }
        holding.erase(dead);
        std::uint64_t notify = 0;
        if (const auto it = hub.destroyed.find(id); it != hub.destroyed.end()) {
            notify = it->second;
            hub.destroyed.erase(it);
        }
        const pid_t requester = notify != 0 ? home_of(notify) : 0;
        if (notify != 0 && requester != dead && reachable(requester)) {
            std::uint32_t total = 0;
            for (const auto& [pid, count] : holding) total += count;
            hub.home[id] = requester;
            holding.erase(requester);
            if (!holding.empty()) hub.holders[id] = std::move(holding);
            return_receive(id, notify, total);
            continue;
        }
        for (const auto& [pid, count] : holding) {
            if (reachable(pid)) post_to(pid, wire::Kind::kDead, id, 0);
        }
    }
    std::vector<std::pair<std::uint64_t, std::uint32_t>> held;
    for (const auto& [id, holding] : hub.holders) {
        if (const auto it = holding.find(dead); it != holding.end()) held.emplace_back(id, it->second);
    }
    for (const auto& [id, count] : held) {
        drop_holder(id, dead, count);
        if (const pid_t at = home_of(id); reachable(at)) post_to(at, wire::Kind::kRelease, id, count);
    }
    std::erase_if(hub.names, [&](const auto& entry) { return home_of(entry.second) == dead; });
    std::erase_if(hub.destroyed, [&](const auto& entry) { return home_of(entry.second) == dead; });
    std::erase_if(hub.settled, [&](std::uint64_t id) { return home_of(id) == dead; });
    hub.tasks_held.erase(dead);
    for (auto& [holder, pids] : hub.tasks_held) pids.erase(dead);
    // Another fallback home would bounce frames for the dead port back here without end.
    std::erase_if(hub.home, [&](const auto& entry) {
        return entry.second == dead && static_cast<pid_t>(entry.first >> 32) == dead;
    });
}

void drop_peer(int fd) {
    Lock lock(state().mutex);
    const auto it = state().by_fd.find(fd);
    if (it == state().by_fd.end()) return;
    ::epoll_ctl(state().epoll, EPOLL_CTL_DEL, fd, nullptr);
    ::close(fd);
    const pid_t pid = it->second;
    state().by_fd.erase(it);
    const auto peer = state().peers.find(pid);
    if (peer == state().peers.end() || peer->second.fd != fd) return;
    state().peers.erase(peer);
    bury(pid);
}

void accept_peers() {
    for (;;) {
        const int fd = ::accept4(state().listener, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) {
            if (errno == EINTR || errno == ECONNABORTED) continue;
            // Out of descriptors, it would be told of the same connection without end.
            if (errno != EAGAIN && errno != EWOULDBLOCK) ::poll(nullptr, 0, 50);
            return;
        }
        ucred peer{};
        socklen_t size = sizeof peer;
        if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0 || peer.uid != ::getuid()) {
            ::close(fd);
            continue;
        }
        Lock lock(state().mutex);
        if (const auto old = state().peers.find(peer.pid); old != state().peers.end()) {
            // A reused pid or an exec: the old connection's process is gone.
            ::epoll_ctl(state().epoll, EPOLL_CTL_DEL, old->second.fd, nullptr);
            ::close(old->second.fd);
            state().by_fd.erase(old->second.fd);
            std::erase_if(state().gathering.waiting,
                          [&](const auto& waiting) { return waiting.closed && waiting.fd == old->second.fd; });
            state().peers.erase(old);
            bury(peer.pid);
        }
        epoll_event event{};
        event.events = EPOLLIN | EPOLLRDHUP;
        event.data.fd = fd;
        if (::epoll_ctl(state().epoll, EPOLL_CTL_ADD, fd, &event) != 0) {
            ::close(fd);
            continue;
        }
        state().peers[peer.pid].fd = fd;
        state().by_fd[fd] = peer.pid;
    }
}

void read_peer(int fd, pid_t pid) {
    constexpr int kTurn = 64;
    for (int taken = 0; taken < kTurn; ++taken) {
        std::optional<wire::Datagram> datagram = wire::receive(fd, false);
        if (datagram) {
            if (state().gathering.on && !is_hello(*datagram)) {
                state().gathering.waiting.push_back({std::move(*datagram), fd, pid, false});
            } else {
                route(std::move(*datagram), pid);
            }
            continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) return;
        if (errno == EMSGSIZE) continue;
        if (state().gathering.on) {
            // After what it sent.
            ::epoll_ctl(state().epoll, EPOLL_CTL_DEL, fd, nullptr);
            state().gathering.waiting.push_back({{}, fd, pid, true});
        } else {
            drop_peer(fd);
        }
        return;
    }
}

// Needs the hub's mutex.
void meet(const wire::Packet& hello, pid_t from) {
    Hub& hub = state();
    Gathering& now = hub.gathering;
    if (!now.on) now.started = Clock::now();
    now.on = true;
    now.last = Clock::now();
    if (!hello.name.empty()) {
        hub.names.try_emplace(hello.name, hello.id);
        now.named.push_back(hello.id);
        return;
    }
    for (std::size_t i = 0; i < std::min(hello.moved.size(), hello.kept.size()); ++i) {
        const std::uint64_t id = hello.moved[i];
        if (static_cast<pid_t>(id >> 32) != from) hub.home[id] = from;
        now.homed[id] = static_cast<std::uint32_t>(hello.kept[i]);
        hub.settled.insert(id);
    }
    for (const std::uint64_t id : hello.sent) {
        hub.holders[id][from] = 1;
        now.held.emplace_back(id, from);
    }
    for (std::size_t i = 0; i + 1 < hello.watch.size(); i += 2) hub.destroyed[hello.watch[i]] = hello.watch[i + 1];
}

// Needs the hub's mutex. A connected maker isn't enough: its port may have moved to a process that isn't.
bool all_met() {
    const Gathering& now = state().gathering;
    const auto at = Clock::now();
    if (at - now.last < Gathering::kQuiet) return false;
    if (at - now.started >= Gathering::kLongest) return true;
    return std::ranges::none_of(now.held, [](const auto& held) {
        const auto maker = static_cast<pid_t>(held.first >> 32);
        return !state().settled.contains(held.first) && ::kill(maker, 0) == 0;
    });
}

// What was on its way through the dead hub is lost: a right in it ends here, as with a message that is destroyed.
void settle() {
    std::deque<Gathering::Waiting> waiting;
    {
        Lock lock(state().mutex);
        Hub& hub = state();
        Gathering now = std::exchange(hub.gathering, {});
        waiting = std::move(now.waiting);
        for (const auto& [id, pid] : now.held) {
            if (!hub.settled.contains(id)) {
                kill_port(id);
            } else if (!now.homed.contains(id)) {
                post_to(home_of(id), wire::Kind::kRetain, id, 1);  // settled without this late one
            }
        }
        for (const std::uint64_t id : now.named) {
            if (!hub.settled.contains(id)) kill_port(id);
        }
        for (const auto& [id, counted] : now.homed) {
            std::uint32_t held = 0;
            if (const auto it = hub.holders.find(id); it != hub.holders.end()) {
                for (const auto& [pid, count] : it->second) held += count;
            }
            if (counted > held) post_to(home_of(id), wire::Kind::kRelease, id, counted - held);
            if (counted < held) post_to(home_of(id), wire::Kind::kRetain, id, held - counted);
        }
    }
    for (Gathering::Waiting& next : waiting) {
        if (next.closed) {
            drop_peer(next.fd);
        } else {
            route(std::move(next.datagram), next.pid);
        }
    }
}

void run() {
    pthread_setname_np(pthread_self(), mach::kHubThread);
    epoll_event events[16];
    for (;;) {
        const bool gathering = state().gathering.on;
        const int count =
            ::epoll_wait(state().epoll, events, 16, gathering ? static_cast<int>(Gathering::kCheck.count()) : -1);
        if (count < 0) {
            if (errno == EINTR) continue;
            return;
        }
        for (int i = 0; i < count; ++i) {
            const int fd = events[i].data.fd;
            if (fd == state().listener) {
                accept_peers();
                continue;
            }
            if (fd == state().wake) {
                std::uint64_t ignored;
                [[maybe_unused]] const ssize_t drained = ::read(fd, &ignored, sizeof ignored);
                std::deque<wire::Datagram> inbox;
                {
                    Lock lock(state().mutex);
                    inbox.swap(state().inbox);
                }
                for (const wire::Datagram& datagram : inbox) deliver_here(datagram);
                state().answered = state().asked.load();
                continue;
            }
            pid_t pid;
            {
                Lock lock(state().mutex);
                const auto it = state().by_fd.find(fd);
                if (it == state().by_fd.end()) continue;
                pid = it->second;
                if ((events[i].events & EPOLLOUT) != 0) flush(state().peers[pid]);
            }
            if ((events[i].events & (EPOLLIN | EPOLLHUP | EPOLLRDHUP | EPOLLERR)) != 0) read_peer(fd, pid);
        }
        bool met;
        {
            Lock lock(state().mutex);
            met = state().gathering.on && all_met();
        }
        if (met) settle();
    }
}

}  // namespace

bool start(const std::string& socket_path, bool restored) {
    Lock lock(state().mutex);
    if (state().running) return true;
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (socket_path.size() >= sizeof address.sun_path) {
        std::fprintf(stderr, "[nightcap] mach: %s is too long for a socket path\n", socket_path.c_str());
        return false;
    }
    std::memcpy(address.sun_path, socket_path.c_str(), socket_path.size() + 1);
    const int listener = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    // A socket left by a session that crashed; the instance lock says the folder is ours.
    ::unlink(socket_path.c_str());
    if (listener < 0 || ::bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0 ||
        ::listen(listener, 16) != 0) {
        std::fprintf(stderr, "[nightcap] mach: cannot listen on %s: %s\n", socket_path.c_str(), std::strerror(errno));
        if (listener >= 0) ::close(listener);
        return false;
    }
    const int epoll = ::epoll_create1(EPOLL_CLOEXEC);
    const int wake = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    epoll_event event{};
    event.events = EPOLLIN;
    event.data.fd = listener;
    const bool added = epoll >= 0 && wake >= 0 && ::epoll_ctl(epoll, EPOLL_CTL_ADD, listener, &event) == 0;
    event.data.fd = wake;
    if (!added || ::epoll_ctl(epoll, EPOLL_CTL_ADD, wake, &event) != 0) {
        for (const int fd : {listener, epoll, wake}) {
            if (fd >= 0) ::close(fd);
        }
        return false;
    }
    state().listener = listener;
    state().epoll = epoll;
    state().wake = wake;
    state().running = true;
    state().gathering.on = restored;
    state().gathering.started = state().gathering.last = Clock::now();
    std::thread(run).detach();
    return true;
}

bool serving() {
    constexpr unsigned kMissed = 10;
    const unsigned asked = ++state().asked;
    const std::uint64_t one = 1;
    [[maybe_unused]] const ssize_t written = ::write(state().wake, &one, sizeof one);
    return asked - state().answered <= kMissed;
}

void route(wire::Datagram datagram, pid_t from) {
    const std::optional<wire::Packet> packet = wire::unpack(datagram, false);
    if (!packet) return;
    switch (packet->kind) {
    case wire::Kind::kMessage: {
        wire::stamp_sender(datagram, from);
        Lock lock(state().mutex);
        Hub& hub = state();
        const pid_t to = home_of(packet->id);
        // A process passes on only its own task or thread rights, or those of a task it was sent.
        std::vector<bool> keep;
        for (const std::uint64_t pid : packet->tasks) {
            keep.push_back(static_cast<pid_t>(pid) == from || holds_task(from, static_cast<pid_t>(pid)));
        }
        if (std::ranges::find(keep, false) != keep.end()) wire::blank_tasks(datagram, keep);
        std::vector<bool> from_home;
        for (const std::uint64_t id : packet->sent) from_home.push_back(home_of(id) == from);
        for (const std::uint64_t id : packet->moved) {
            hub.home[id] = to;
            hub.destroyed.erase(id);
            drop_holder(id, to, ~0u);  // its count there is local now
        }
        for (const std::uint64_t id : packet->kept) add_holder(id, from, 1);
        for (std::size_t i = 0; i + 1 < packet->watch.size(); i += 2)
            hub.destroyed[packet->watch[i]] = packet->watch[i + 1];
        const bool delivered = reachable(to);
        std::unordered_map<std::uint64_t, std::uint32_t> retained;
        for (const std::uint64_t id : packet->retain) ++retained[id];
        // Ahead of the frame, so a right that lands at its home finds its count already there; after
        // it for a port this frame moves, whose new home learns of the port from the frame.
        const auto moved_here = [&](std::uint64_t id) {
            return std::find(packet->moved.begin(), packet->moved.end(), id) != packet->moved.end();
        };
        std::vector<bool> retains;
        std::vector<std::uint64_t> late;
        for (const std::uint64_t id : packet->sent) {
            const auto kept = retained.find(id);
            const bool retain = kept != retained.end() && kept->second > 0;
            if (retain) {
                --kept->second;
                if (moved_here(id)) {
                    late.push_back(id);
                } else if (const pid_t at = home_of(id); reachable(at)) {
                    post_to(at, wire::Kind::kRetain, id, 1);
                }
            }
            retains.push_back(retain);
        }
        if (delivered) {
            for (std::size_t i = 0; i < keep.size(); ++i) {
                const auto pid = static_cast<pid_t>(packet->tasks[i]);
                if (keep[i] && pid != to) hub.tasks_held[to].insert(pid);
            }
            post_to(to, std::move(datagram));
            for (const std::uint64_t id : late) post_to(to, wire::Kind::kRetain, id, 1);
        } else {
            for (const std::uint64_t id : packet->moved) kill_port(id);  // the receive rights die with the frame
        }
        for (std::size_t i = 0; i < packet->sent.size(); ++i) {
            const std::uint64_t id = packet->sent[i];
            const pid_t at = home_of(id);
            if (!retains[i] && !from_home[i]) drop_holder(id, from, 1);
            if (at == to) continue;
            if (delivered) {
                add_holder(id, to, 1);
            } else if (reachable(at)) {
                post_to(at, wire::Kind::kRelease, id, 1);  // the right dies with the frame
            }
        }
        return;
    }
    case wire::Kind::kRelease:
    case wire::Kind::kRetain: {
        Lock lock(state().mutex);
        const auto claimed = static_cast<std::uint32_t>(packet->code);
        // Only counts the table gives the sender: a forked child's copied proxies hold none.
        const std::uint32_t count = packet->request == link::kForwarded    ? claimed
                                    : packet->kind == wire::Kind::kRelease ? drop_holder(packet->id, from, claimed)
                                                                           : 0;
        const pid_t at = home_of(packet->id);
        if (count != 0 && at != from && reachable(at)) post_to(at, packet->kind, packet->id, count);
        return;
    }
    case wire::Kind::kWatchDestroyed: {
        Lock lock(state().mutex);
        if (packet->other == 0) {
            state().destroyed.erase(packet->id);
        } else {
            state().destroyed[packet->id] = packet->other;
        }
        return;
    }
    case wire::Kind::kDead: {
        Lock lock(state().mutex);
        if (home_of(packet->id) != from) return;
        kill_port(packet->id);
        return;
    }
    case wire::Kind::kCheckIn:
    case wire::Kind::kLookUp: {
        link::Reply reply;
        {
            Lock space_lock(space().mutex);
            reply =
                packet->kind == wire::Kind::kCheckIn ? check_in(packet->name, packet->id) : look_up(packet->name, from);
        }
        wire::Packet answer;
        answer.kind = wire::Kind::kReply;
        answer.request = packet->request;
        answer.code = reply.code;
        answer.id = reply.id;
        std::optional<wire::Datagram> out = wire::pack(answer);
        if (!out) return;
        Lock lock(state().mutex);
        send_to(from, std::move(*out));
        return;
    }
    case wire::Kind::kTrace: {
        Lock lock(state().mutex);
        const auto target = static_cast<pid_t>(packet->id);
        if (target == from || !holds_task(from, target) || !reachable(target)) {
            reply_to(from, packet->request, abi::DARWIN_KERN_NO_ACCESS);
            return;
        }
        wire::Packet ask = *packet;
        ask.other = static_cast<std::uint64_t>(from);
        if (std::optional<wire::Datagram> out = wire::pack(ask)) post_to(target, std::move(*out));
        return;
    }
    case wire::Kind::kTraced: {
        Lock lock(state().mutex);
        reply_to(static_cast<pid_t>(packet->other), packet->request, packet->code);
        return;
    }
    case wire::Kind::kHello: {
        Lock lock(state().mutex);
        meet(*packet, from);
        return;
    }
    case wire::Kind::kReply: return;
    }
}

link::Reply check_in(const std::string& name, std::uint64_t id) {
    Lock lock(state().mutex);
    const auto it = state().names.find(name);
    if (it != state().names.end() && it->second != id && live(it->second)) return {kBootstrapServiceActive, 0};
    state().names[name] = id;
    return {0, id};
}

link::Reply look_up(const std::string& name, pid_t from) {
    Lock lock(state().mutex);
    const auto it = state().names.find(name);
    if (it == state().names.end() || !live(it->second)) return {kBootstrapUnknownService, 0};
    const std::uint64_t id = it->second;
    if (const pid_t at = home_of(id); at != from) {
        add_holder(id, from, 1);
        post_to(at, wire::Kind::kRetain, id, 1);
    }
    return {0, id};
}

void lock_for_fork() { state().mutex.lock(); }

void unlock_after_fork(bool child) {
    state().mutex.unlock();
    if (!child || !state().running) return;
    // The forked child links to its parent's hub by path, as a helper does.
    for (const auto& [fd, pid] : state().by_fd) ::close(fd);
    for (const int fd : {state().listener, state().epoll, state().wake}) ::close(fd);
    state().by_fd.clear();
    state().peers.clear();
    state().inbox.clear();
    state().listener = state().epoll = state().wake = -1;
    state().running = false;
}

}  // namespace nightcap::darwin::ipc::hub
