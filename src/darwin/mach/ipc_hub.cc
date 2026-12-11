// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// The hub, in the top process: bootstrap names, where each moved receive right
// lives, and one non-blocking connection per helper, served by one epoll thread.

#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>

#include "ipc_link.h"

namespace nightcap::darwin::ipc::hub {
namespace {

struct Peer {
    int fd = -1;
    std::deque<wire::Datagram> out;
    bool watching_out = false;
};

struct Hub {
    std::mutex mutex;
    bool running = false;
    int listener = -1, epoll = -1, wake = -1;
    std::map<std::string, std::uint64_t> names;
    std::unordered_map<std::uint64_t, pid_t> home;
    std::unordered_map<pid_t, Peer> peers;
    std::unordered_map<int, pid_t> by_fd;
    std::deque<wire::Datagram> inbox;
};

Hub& state() {
    static auto* value = new Hub;
    return *value;
}

using Lock = std::unique_lock<std::mutex>;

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
    wire::from_packet(*packet);
}

void drop_peer(int fd) {
    Lock lock(state().mutex);
    const auto it = state().by_fd.find(fd);
    if (it == state().by_fd.end()) return;
    ::epoll_ctl(state().epoll, EPOLL_CTL_DEL, fd, nullptr);
    ::close(fd);
    if (const auto peer = state().peers.find(it->second); peer != state().peers.end() && peer->second.fd == fd) {
        state().peers.erase(peer);
    }
    state().by_fd.erase(it);
}

void accept_peers() {
    for (;;) {
        const int fd = ::accept4(state().listener, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) {
            if (errno == EINTR) continue;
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
            ::epoll_ctl(state().epoll, EPOLL_CTL_DEL, old->second.fd, nullptr);
            ::close(old->second.fd);
            state().by_fd.erase(old->second.fd);
            state().peers.erase(old);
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
    for (;;) {
        std::optional<wire::Datagram> datagram = wire::receive(fd, false);
        if (datagram) {
            route(std::move(*datagram), pid, true);
            continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) return;
        if (errno == EMSGSIZE) continue;
        drop_peer(fd);
        return;
    }
}

void run() {
    epoll_event events[16];
    for (;;) {
        const int count = ::epoll_wait(state().epoll, events, 16, -1);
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
    }
}

}  // namespace

bool start(const std::string& socket_path) {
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
    std::thread(run).detach();
    return true;
}

void route(wire::Datagram datagram, pid_t from, bool on_hub_thread) {
    const std::optional<wire::Packet> packet = wire::unpack(datagram, false);
    if (!packet) return;
    switch (packet->kind) {
    case wire::Kind::kMessage: {
        Lock lock(state().mutex);
        const pid_t to = home_of(packet->id);
        for (const std::uint64_t moved : packet->moved) state().home[moved] = to;
        if (to != ::getpid()) {
            send_to(to, std::move(datagram));
        } else if (!on_hub_thread) {
            // The caller may hold space().mutex, so the hub thread delivers it.
            state().inbox.push_back(std::move(datagram));
            const std::uint64_t one = 1;
            [[maybe_unused]] const ssize_t written = ::write(state().wake, &one, sizeof one);
        } else {
            lock.unlock();
            deliver_here(datagram);
        }
        return;
    }
    case wire::Kind::kCheckIn:
    case wire::Kind::kLookUp: {
        link::Reply reply;
        {
            Lock space_lock(space().mutex);
            reply = packet->kind == wire::Kind::kCheckIn ? check_in(packet->name, packet->id) : look_up(packet->name);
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
    case wire::Kind::kReply: return;
    }
}

link::Reply check_in(const std::string& name, std::uint64_t id) {
    Lock lock(state().mutex);
    const auto it = state().names.find(name);
    if (it != state().names.end() && live(it->second)) return {kBootstrapServiceActive, 0};
    state().names[name] = id;
    return {0, id};
}

link::Reply look_up(const std::string& name) {
    Lock lock(state().mutex);
    const auto it = state().names.find(name);
    if (it == state().names.end() || !live(it->second)) return {kBootstrapUnknownService, 0};
    return {0, it->second};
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
