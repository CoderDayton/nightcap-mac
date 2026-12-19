// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ipc_wire.h"

#include "ipc_link.h"

#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <string>

namespace nightcap::darwin::ipc::wire {
namespace {

constexpr std::uint32_t kBodyInMemfd = 1;
constexpr std::size_t kMaxDatagram = 2 * kInline;
constexpr std::size_t kRightSize = 9, kMessageMin = 38, kPortMin = 50, kPortDescriptor = 12, kOolDescriptor = 16;

constexpr std::size_t kLists = 6;

struct [[gnu::packed]] Head {
    std::uint32_t kind, request;
    std::int32_t code;
    std::uint32_t flags;
    std::uint64_t id, other;
    std::uint32_t name_size;
    std::uint32_t list_sizes[kLists];
    std::uint64_t body_size;
};

template <typename P>
auto lists(P& p) {
    return std::array{&p.moved, &p.kept, &p.sent, &p.retain, &p.watch, &p.tasks};
}

struct Writer {
    std::vector<std::byte> out;
    void raw(const void* p, std::size_t n) {
        const auto* b = static_cast<const std::byte*>(p);
        out.insert(out.end(), b, b + n);
    }
    template <typename T>
    void put(T v) {
        raw(&v, sizeof v);
    }
    void blob(std::span<const std::byte> b) {
        put<std::uint64_t>(b.size());
        raw(b.data(), b.size());
    }
};

class Reader {
public:
    explicit Reader(std::span<const std::byte> in) : in_(in) {}
    bool done() const { return ok_ && at_ == in_.size(); }
    bool ok() const { return ok_; }
    void fail() { ok_ = false; }
    template <typename T>
    T get() {
        T v{};
        if (!ok_ || sizeof v > in_.size() - at_) {
            ok_ = false;
            return v;
        }
        std::memcpy(&v, in_.data() + at_, sizeof v);
        at_ += sizeof v;
        return v;
    }
    std::vector<std::byte> blob() {
        const auto n = get<std::uint64_t>();
        if (!ok_ || n > in_.size() - at_) {
            ok_ = false;
            return {};
        }
        std::vector<std::byte> out(in_.begin() + static_cast<std::ptrdiff_t>(at_),
                                   in_.begin() + static_cast<std::ptrdiff_t>(at_ + n));
        at_ += n;
        return out;
    }
    // A count of items at least min bytes each, so a corrupt one can't reserve gigabytes.
    std::uint32_t count(std::size_t min) {
        const auto n = get<std::uint32_t>();
        if (ok_ && n > (in_.size() - at_) / min) ok_ = false;
        return ok_ ? n : 0;
    }

private:
    std::span<const std::byte> in_;
    std::size_t at_ = 0;
    bool ok_ = true;
};

void put_right(Writer& w, const WireRight& r) {
    w.put(static_cast<std::uint8_t>(r.type));
    w.put(r.id);
}

WireRight get_right(Reader& r) {
    const auto type = r.get<std::uint8_t>();
    const auto id = r.get<std::uint64_t>();
    if (type > static_cast<std::uint8_t>(RightType::kKernel)) r.fail();
    return {static_cast<RightType>(type), id};
}

void put_message(Writer& w, const WireMessage& m) {
    w.put(m.sender);
    w.blob(m.bytes);
    put_right(w, m.dest);
    put_right(w, m.reply);
    w.put(static_cast<std::uint32_t>(m.carried.size()));
    for (const auto& [offset, right] : m.carried) {
        w.put(offset);
        put_right(w, right);
    }
    w.put(static_cast<std::uint32_t>(m.ool.size()));
    for (const auto& [offset, data] : m.ool) {
        w.put(offset);
        w.blob(data);
    }
}

WireMessage get_message(Reader& r) {
    WireMessage m;
    m.sender = r.get<std::int32_t>();
    m.bytes = r.blob();
    if (m.bytes.size() < sizeof(Header)) r.fail();
    m.dest = get_right(r);
    m.reply = get_right(r);
    // receive() writes names and addresses at these offsets.
    for (std::uint32_t n = r.count(8 + kRightSize); n > 0; --n) {
        const auto offset = r.get<std::uint64_t>();
        if (offset > m.bytes.size() || m.bytes.size() - offset < kPortDescriptor) r.fail();
        m.carried.emplace_back(offset, get_right(r));
    }
    for (std::uint32_t n = r.count(16); n > 0; --n) {
        const auto offset = r.get<std::uint64_t>();
        if (offset > m.bytes.size() || m.bytes.size() - offset < kOolDescriptor) r.fail();
        m.ool.emplace_back(offset, r.blob());
    }
    return m;
}

int make_memfd(std::span<const std::byte> body) {
    const int fd = ::memfd_create("nightcap-mach", MFD_CLOEXEC);
    if (fd < 0) return -1;
    for (std::size_t done = 0; done < body.size();) {
        const ssize_t n = ::write(fd, body.data() + done, body.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            ::close(fd);
            return -1;
        }
        done += static_cast<std::size_t>(n);
    }
    return fd;
}

bool read_memfd(int fd, std::uint64_t size, std::vector<std::byte>& body) {
    // Sized from the file, not the sender's claim, before allocating.
    struct stat info{};
    if (::fstat(fd, &info) != 0 || static_cast<std::uint64_t>(info.st_size) != size) return false;
    body.resize(size);
    for (std::size_t done = 0; done < body.size();) {
        const ssize_t n = ::pread(fd, body.data() + done, body.size() - done, static_cast<off_t>(done));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        done += static_cast<std::size_t>(n);
    }
    return true;
}

}  // namespace

Datagram& Datagram::operator=(Datagram&& other) noexcept {
    if (this != &other) {
        if (fd_ >= 0) ::close(fd_);
        bytes_ = std::move(other.bytes_);
        fd_ = std::exchange(other.fd_, -1);
    }
    return *this;
}

Datagram::~Datagram() {
    if (fd_ >= 0) ::close(fd_);
}

std::vector<std::byte> encode(const Body& body) {
    Writer w;
    put_message(w, body.message);
    w.put(static_cast<std::uint32_t>(body.moved.size()));
    for (const WirePort& p : body.moved) {
        w.put(p.id);
        for (const std::uint32_t v : {p.srights, p.mscount, p.seqno, p.qlimit, p.no_senders_sync}) w.put(v);
        put_right(w, p.no_senders);
        put_right(w, p.destroyed);
        w.put(static_cast<std::uint32_t>(p.queue.size()));
        for (const WireMessage& m : p.queue) put_message(w, m);
    }
    return std::move(w.out);
}

std::optional<Body> decode(std::span<const std::byte> bytes) {
    Reader r(bytes);
    Body body;
    body.message = get_message(r);
    for (std::uint32_t n = r.count(kPortMin); n > 0 && r.ok(); --n) {
        WirePort p;
        p.id = r.get<std::uint64_t>();
        for (std::uint32_t* v : {&p.srights, &p.mscount, &p.seqno, &p.qlimit, &p.no_senders_sync}) {
            *v = r.get<std::uint32_t>();
        }
        p.no_senders = get_right(r);
        p.destroyed = get_right(r);
        for (std::uint32_t q = r.count(kMessageMin); q > 0 && r.ok(); --q) p.queue.push_back(get_message(r));
        body.moved.push_back(std::move(p));
    }
    if (!r.done()) return std::nullopt;
    return body;
}

std::optional<Datagram> pack(const Packet& packet) {
    std::size_t head_size = sizeof(Head) + packet.name.size();
    for (const auto* list : lists(packet)) head_size += list->size() * sizeof(std::uint64_t);
    if (head_size > kInline) return std::nullopt;
    const bool memfd = packet.body.size() > kInline;
    Head head{};
    head.kind = static_cast<std::uint32_t>(packet.kind);
    head.request = packet.request;
    head.code = packet.code;
    head.flags = memfd ? kBodyInMemfd : 0;
    head.id = packet.id;
    head.other = packet.other;
    head.name_size = static_cast<std::uint32_t>(packet.name.size());
    for (std::size_t i = 0; i < kLists; ++i) head.list_sizes[i] = static_cast<std::uint32_t>(lists(packet)[i]->size());
    head.body_size = packet.body.size();
    Writer w;
    w.out.reserve(head_size + (memfd ? 0 : packet.body.size()));
    w.raw(&head, sizeof head);
    w.raw(packet.name.data(), packet.name.size());
    for (const auto* list : lists(packet)) {
        for (const std::uint64_t id : *list) w.put(id);
    }
    int fd = -1;
    if (memfd) {
        fd = make_memfd(packet.body);
        if (fd < 0) return std::nullopt;
    } else {
        w.raw(packet.body.data(), packet.body.size());
    }
    return Datagram(std::move(w.out), fd);
}

std::optional<Packet> unpack(const Datagram& datagram, bool with_body) {
    const std::vector<std::byte>& bytes = datagram.bytes();
    Head head{};
    if (bytes.size() < sizeof head) return std::nullopt;
    std::memcpy(&head, bytes.data(), sizeof head);
    if (head.kind < static_cast<std::uint32_t>(Kind::kMessage) ||
        head.kind > static_cast<std::uint32_t>(Kind::kTraced)) {
        return std::nullopt;
    }
    std::size_t at = sizeof head;
    if (head.name_size > bytes.size() - at) return std::nullopt;
    Packet packet;
    packet.kind = static_cast<Kind>(head.kind);
    packet.request = head.request;
    packet.code = head.code;
    packet.id = head.id;
    packet.other = head.other;
    packet.name.assign(reinterpret_cast<const char*>(bytes.data() + at), head.name_size);
    at += head.name_size;
    for (std::size_t i = 0; i < kLists; ++i) {
        const std::uint32_t count = head.list_sizes[i];
        if (count > (bytes.size() - at) / sizeof(std::uint64_t)) return std::nullopt;
        std::vector<std::uint64_t>& list = *lists(packet)[i];
        list.resize(count);
        if (count != 0) std::memcpy(list.data(), bytes.data() + at, count * sizeof(std::uint64_t));
        at += count * sizeof(std::uint64_t);
    }
    const bool memfd = (head.flags & kBodyInMemfd) != 0;
    if (memfd ? (datagram.fd() < 0 || at != bytes.size()) : head.body_size != bytes.size() - at) return std::nullopt;
    if (!with_body) return packet;
    if (memfd) {
        if (!read_memfd(datagram.fd(), head.body_size, packet.body)) return std::nullopt;
    } else {
        packet.body.assign(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.end());
    }
    return packet;
}

void stamp_sender(Datagram& datagram, pid_t sender) {
    std::vector<std::byte>& bytes = datagram.bytes();
    if (bytes.size() < sizeof(Head)) return;
    const auto other = static_cast<std::uint64_t>(sender);
    std::memcpy(bytes.data() + offsetof(Head, other), &other, sizeof other);
}

bool send(int socket, const Datagram& datagram, bool wait) {
    iovec iov{const_cast<std::byte*>(datagram.bytes().data()), datagram.bytes().size()};
    msghdr message{};
    message.msg_iov = &iov;
    message.msg_iovlen = 1;
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};
    if (datagram.fd() >= 0) {
        message.msg_control = control;
        message.msg_controllen = sizeof control;
        cmsghdr* header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(sizeof(int));
        const int fd = datagram.fd();
        std::memcpy(CMSG_DATA(header), &fd, sizeof fd);
    }
    for (;;) {
        const ssize_t n = ::sendmsg(socket, &message, MSG_NOSIGNAL | (wait ? 0 : MSG_DONTWAIT));
        if (n >= 0) return static_cast<std::size_t>(n) == datagram.bytes().size();
        if (errno != EINTR) return false;
    }
}

std::optional<Datagram> receive(int socket, bool wait) {
    // Reused per thread: each datagram copies out only its own length.
    thread_local std::vector<std::byte> buffer(kMaxDatagram);
    iovec iov{buffer.data(), buffer.size()};
    msghdr message{};
    message.msg_iov = &iov;
    message.msg_iovlen = 1;
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int) * 4)] = {};
    message.msg_control = control;
    message.msg_controllen = sizeof control;
    ssize_t n;
    do {
        n = ::recvmsg(socket, &message, MSG_CMSG_CLOEXEC | (wait ? 0 : MSG_DONTWAIT));
    } while (n < 0 && errno == EINTR);
    int fd = -1;
    for (cmsghdr* header = n > 0 ? CMSG_FIRSTHDR(&message) : nullptr; header != nullptr;
         header = CMSG_NXTHDR(&message, header)) {
        if (header->cmsg_level != SOL_SOCKET || header->cmsg_type != SCM_RIGHTS) continue;
        const std::size_t count = (header->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        for (std::size_t i = 0; i < count; ++i) {
            int received;
            std::memcpy(&received, CMSG_DATA(header) + i * sizeof(int), sizeof received);
            if (fd < 0) {
                fd = received;
            } else {
                ::close(received);
            }
        }
    }
    if (n <= 0) {
        if (n == 0) errno = 0;
        return std::nullopt;
    }
    if ((message.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) != 0) {
        if (fd >= 0) ::close(fd);
        errno = EMSGSIZE;
        return std::nullopt;
    }
    return Datagram(std::vector<std::byte>(buffer.begin(), buffer.begin() + n), fd);
}

namespace {

struct Out {
    Packet& packet;
    std::vector<WirePort> moved;
};

WireMessage out_message(Message& m, Out& out);

WirePort out_port(const std::shared_ptr<Port>& port, Out& out);

// A task, thread or host right crosses as the kind and the pid or tid it names, which mean the same in
// every process; clocks and semaphores stay where they are.
constexpr int kKindShift = 56;

WireRight out_kernel(Name name, Out& out) {
    const std::optional<mach::Port> port = mach::find_port(name);
    if (!port) return {};
    std::uint64_t id = 0;
    switch (port->kind) {
    case mach::Kind::kTask: {
        const pid_t pid = name == mach::kTaskPort ? ::getpid() : port->value;
        id = static_cast<std::uint32_t>(pid);
        out.packet.tasks.push_back(static_cast<std::uint64_t>(pid));
        break;
    }
    case mach::Kind::kThread: {
        const pid_t owner = mach::thread_owner(port->value);
        if (owner == 0) return {};
        id = static_cast<std::uint32_t>(port->value);
        out.packet.tasks.push_back(static_cast<std::uint64_t>(owner));
        break;
    }
    case mach::Kind::kHost: break;
    default: return {};
    }
    return {RightType::kKernel, std::uint64_t{static_cast<std::uint8_t>(port->kind)} << kKindShift | id};
}

// A send right on the wire carries one count at its home (Port::remote_refs).
WireRight out_right(Right right, Out& out) {
    switch (right.type) {
    case RightType::kNone: return {RightType::kNone, right.kernel};
    case RightType::kKernel: return out_kernel(right.kernel, out);
    case RightType::kSend: {
        if (!right.port || right.port->dead) return {RightType::kNone, kDead};
        Port& port = *right.port;
        const std::uint64_t id = export_port(right.port);
        out.packet.sent.push_back(id);
        if (!port.remote) {
            ++port.remote_refs;
        } else if (--port.srights == 0 && port.counted) {
            port.counted = false;
        } else {
            out.packet.retain.push_back(id);
        }
        return {RightType::kSend, id};
    }
    case RightType::kSendOnce:
        if (!right.port || right.port->dead) return {RightType::kNone, kDead};
        return {RightType::kSendOnce, export_port(right.port)};
    case RightType::kReceive: {
        const std::uint64_t id = export_port(right.port);
        out.moved.push_back(out_port(right.port, out));
        return {RightType::kReceive, id};
    }
    }
    return {};
}

// A message's destination right is used up on receipt, so it travels without a count.
WireRight out_dest(Right right) {
    if (right.type == RightType::kKernel) return {};
    if (right.type == RightType::kNone || !right.port) return {RightType::kNone, right.kernel};
    if (right.port->dead) return {RightType::kNone, kDead};
    const std::uint64_t id = export_port(right.port);
    if (right.type == RightType::kSend) {
        --right.port->srights;
        // A port still home is moving with its queue (out_port): its new home counts these again.
        if (right.port->remote) check_no_senders(right.port);
    }
    return {right.type, id};
}

WirePort out_port(const std::shared_ptr<Port>& port, Out& out) {
    WirePort w;
    w.id = export_port(port);
    // Queued messages go while the port is still home, so their rights to it count as remote.
    std::deque<std::unique_ptr<Message>> queue = std::move(port->queue);
    port->queue.clear();
    for (std::unique_ptr<Message>& message : queue) w.queue.push_back(out_message(*message, out));
    if (port->no_senders) w.no_senders = out_right({RightType::kSendOnce, std::move(port->no_senders), 0}, out);
    if (port->destroyed) w.destroyed = out_right({RightType::kSendOnce, std::move(port->destroyed), 0}, out);
    if (w.destroyed.type == RightType::kSendOnce)
        out.packet.watch.insert(out.packet.watch.end(), {w.id, w.destroyed.id});
    // The new home counts this process once if it keeps send rights.
    const std::uint32_t local = port->srights - port->remote_refs;
    w.srights = port->remote_refs + (local > 0 ? 1 : 0);
    port->remote = true;
    port->srights = local;
    port->remote_refs = 0;
    port->counted = local > 0;
    if (port->counted) out.packet.kept.push_back(w.id);
    space().moved_away.insert(w.id);
    port->room.notify_all();
    w.mscount = port->mscount;
    w.seqno = port->seqno;
    w.qlimit = port->qlimit;
    w.no_senders_sync = port->no_senders_sync;
    return w;
}

WireMessage out_message(Message& m, Out& out) {
    WireMessage w;
    w.sender = m.sender != 0 ? m.sender : static_cast<std::int32_t>(::getpid());
    w.bytes = std::move(m.bytes);
    w.dest = out_dest(std::move(m.dest));
    for (const Message::Carried& carried : m.carried) w.carried.emplace_back(carried.offset, WireRight{});
    // Receive rights last: a send right to a port that moves in this message still counts at its old home.
    for (const bool receive : {false, true}) {
        const auto one = [&](Right& right, WireRight& slot) {
            if ((right.type == RightType::kReceive) == receive) slot = out_right(std::move(right), out);
        };
        one(m.reply, w.reply);
        for (std::size_t i = 0; i < m.carried.size(); ++i) one(m.carried[i].right, w.carried[i].second);
    }
    m.carried.clear();
    for (Message::Ool& ool : m.ool) w.ool.emplace_back(ool.offset, std::move(ool.data));
    m.ool.clear();
    return w;
}

std::shared_ptr<Port> live(std::uint64_t id) {
    const auto it = space().by_global.find(id);
    return it == space().by_global.end() ? nullptr : it->second.lock();
}

using Pids = std::span<const std::uint64_t>;

Right in_right(const WireRight& w, Pids pids) {
    switch (w.type) {
    case RightType::kSend: {
        std::shared_ptr<Port> port = import_port(w.id);
        if (port->dead) {
        } else if (!port->remote) {
            --port->remote_refs;
        } else if (++port->srights, !port->counted) {
            port->counted = true;
        } else {
            link::release_home(w.id, 1);  // one count per holder
        }
        return {RightType::kSend, std::move(port), 0};
    }
    case RightType::kSendOnce: return {RightType::kSendOnce, import_port(w.id), 0};
    case RightType::kKernel: return {RightType::kKernel, nullptr, kernel_name(w.id, pids)};
    case RightType::kReceive: {
        // Only a right listed in Body::moved is a real receive right here.
        std::shared_ptr<Port> port = live(w.id);
        if (!port || port->remote) return {};
        return {RightType::kReceive, std::move(port), 0};
    }
    default: return {RightType::kNone, nullptr, w.id == kDead ? kDead : 0};
    }
}

Right in_dest(const WireRight& w, Pids pids) {
    if (w.type != RightType::kSend) return in_right(w, pids);
    std::shared_ptr<Port> port = import_port(w.id);
    if (!port->dead) ++port->srights;
    return {RightType::kSend, std::move(port), 0};
}

std::unique_ptr<Message> in_message(const WireMessage& w, Pids pids) {
    auto m = std::make_unique<Message>();
    m->bytes = w.bytes;
    m->sender = w.sender;
    m->dest = in_dest(w.dest, pids);
    m->reply = in_right(w.reply, pids);
    for (const auto& [offset, right] : w.carried) m->carried.push_back({offset, in_right(right, pids)});
    for (const auto& [offset, data] : w.ool) m->ool.push_back({offset, data});
    return m;
}

}  // namespace

Name kernel_name(std::uint64_t id, Pids pids) {
    const auto value = static_cast<pid_t>(id & 0xffffffffu);
    const auto allowed = [pids](pid_t pid) {
        return pid > 0 && std::ranges::find(pids, static_cast<std::uint64_t>(pid)) != pids.end();
    };
    switch (static_cast<mach::Kind>(id >> kKindShift)) {
    case mach::Kind::kTask: return allowed(value) ? mach::task_port(value) : 0;
    case mach::Kind::kThread: {
        const pid_t owner = mach::thread_owner(value);
        if (!allowed(owner)) return 0;
        return owner == ::getpid() ? mach::thread_port(value) : mach::other_thread_port(value);
    }
    case mach::Kind::kHost: return mach::kHostPort;
    default: return 0;
    }
}

void blank_tasks(Datagram& datagram, const std::vector<bool>& keep) {
    std::vector<std::byte>& bytes = datagram.bytes();
    Head head{};
    if (bytes.size() < sizeof head) return;
    std::memcpy(&head, bytes.data(), sizeof head);
    std::size_t at = sizeof head + head.name_size;
    for (std::size_t i = 0; i + 1 < kLists; ++i) at += std::size_t{head.list_sizes[i]} * sizeof(std::uint64_t);
    const std::uint64_t none = 0;
    for (std::size_t i = 0; i < keep.size() && i < head.list_sizes[kLists - 1]; ++i) {
        const std::size_t entry = at + i * sizeof(std::uint64_t);
        if (!keep[i] && entry + sizeof none <= bytes.size()) std::memcpy(bytes.data() + entry, &none, sizeof none);
    }
}

Packet to_packet(const std::shared_ptr<Port>& dest, Message& message) {
    Packet packet;
    Out out{packet, {}};
    Body body;
    body.message = out_message(message, out);
    body.moved = std::move(out.moved);
    packet.kind = Kind::kMessage;
    packet.id = export_port(dest);
    for (const WirePort& w : body.moved) packet.moved.push_back(w.id);
    packet.body = encode(body);
    return packet;
}

// A right in a queue that moves with its port counts as the mover's: the hub let it through for that process.
void from_packet(const Packet& packet) {
    std::vector<std::uint64_t> pids = packet.tasks;
    pids.push_back(packet.other);
    std::optional<Body> body = decode(packet.body);
    if (!body) return;
    // Receive rights first, so the messages that name them find real ports.
    std::vector<std::shared_ptr<Port>> ports;
    for (const WirePort& w : body->moved) {
        std::shared_ptr<Port> port = import_port(w.id);
        // A proxy's own count becomes local; the rest of w.srights is other processes'.
        const bool proxy = port->remote;
        const std::uint32_t local = proxy ? port->srights : 0;
        port->remote_refs = w.srights - (proxy && port->counted ? 1 : 0);
        port->srights = local + port->remote_refs;
        port->counted = false;
        port->remote = false;
        port->dead = false;
        space().moved_away.erase(w.id);
        port->mscount = w.mscount;
        port->seqno = w.seqno;
        port->qlimit = w.qlimit;
        port->no_senders_sync = w.no_senders_sync;
        ports.push_back(std::move(port));
    }
    for (std::size_t i = 0; i < ports.size(); ++i) {
        const WirePort& w = body->moved[i];
        if (w.no_senders.type == RightType::kSendOnce) ports[i]->no_senders = in_right(w.no_senders, pids).port;
        if (w.destroyed.type == RightType::kSendOnce) ports[i]->destroyed = in_right(w.destroyed, pids).port;
        for (const WireMessage& m : w.queue) ports[i]->queue.push_back(in_message(m, pids));
    }
    std::unique_ptr<Message> message = in_message(body->message, pids);
    std::shared_ptr<Port> dest = live(packet.id);
    const bool left = space().moved_away.contains(packet.id);
    if (!dest && left) dest = import_port(packet.id);
    // A proxy is only a destination when its receive right left from here, or the frame would loop.
    if (!dest || (dest->remote && !left)) {
        release(*message);
        return;
    }
    deliver(dest, std::move(message));
}

}  // namespace nightcap::darwin::ipc::wire
