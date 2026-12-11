// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ipc_wire.h"

#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace nightcap::darwin::ipc::wire {
namespace {

constexpr std::uint32_t kBodyInMemfd = 1;
constexpr std::size_t kMaxDatagram = 2 * kInline;
constexpr std::size_t kRightSize = 9, kMessageMin = 38, kPortMin = 50, kPortDescriptor = 12, kOolDescriptor = 16;

struct [[gnu::packed]] Head {
    std::uint32_t kind, request;
    std::int32_t code;
    std::uint32_t flags;
    std::uint64_t id;
    std::uint32_t name_size, moved_count;
    std::uint64_t body_size;
};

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
    if (type > static_cast<std::uint8_t>(RightType::kReceive) ||
        type == static_cast<std::uint8_t>(RightType::kKernel)) {
        r.fail();
    }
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
    const std::size_t head_size = sizeof(Head) + packet.name.size() + packet.moved.size() * sizeof(std::uint64_t);
    if (head_size > kInline) return std::nullopt;
    const bool memfd = packet.body.size() > kInline;
    const Head head{
        static_cast<std::uint32_t>(packet.kind),
        packet.request,
        packet.code,
        memfd ? kBodyInMemfd : 0,
        packet.id,
        static_cast<std::uint32_t>(packet.name.size()),
        static_cast<std::uint32_t>(packet.moved.size()),
        packet.body.size()};
    Writer w;
    w.out.reserve(head_size + (memfd ? 0 : packet.body.size()));
    w.raw(&head, sizeof head);
    w.raw(packet.name.data(), packet.name.size());
    for (const std::uint64_t id : packet.moved) w.put(id);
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
        head.kind > static_cast<std::uint32_t>(Kind::kReply)) {
        return std::nullopt;
    }
    std::size_t at = sizeof head;
    if (head.name_size > bytes.size() - at) return std::nullopt;
    Packet packet;
    packet.kind = static_cast<Kind>(head.kind);
    packet.request = head.request;
    packet.code = head.code;
    packet.id = head.id;
    packet.name.assign(reinterpret_cast<const char*>(bytes.data() + at), head.name_size);
    at += head.name_size;
    if (head.moved_count > (bytes.size() - at) / sizeof(std::uint64_t)) return std::nullopt;
    packet.moved.resize(head.moved_count);
    std::memcpy(packet.moved.data(), bytes.data() + at, head.moved_count * sizeof(std::uint64_t));
    at += head.moved_count * sizeof(std::uint64_t);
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

WireMessage out_message(Message& m, std::vector<WirePort>& moved);

WirePort out_port(const std::shared_ptr<Port>& port, std::vector<WirePort>& moved);

WireRight out_right(Right right, std::vector<WirePort>& moved) {
    switch (right.type) {
    case RightType::kNone: return {RightType::kNone, right.kernel};
    case RightType::kKernel: return {};
    case RightType::kSend: {
        if (!right.port || right.port->dead) return {RightType::kNone, kDead};
        const std::uint64_t id = export_port(right.port);
        // A home port keeps the count for the process that now holds the right.
        if (right.port->remote) --right.port->srights;
        return {RightType::kSend, id};
    }
    case RightType::kSendOnce:
        if (!right.port || right.port->dead) return {RightType::kNone, kDead};
        return {RightType::kSendOnce, export_port(right.port)};
    case RightType::kReceive: {
        const std::uint64_t id = export_port(right.port);
        moved.push_back(out_port(right.port, moved));
        return {RightType::kReceive, id};
    }
    }
    return {};
}

WirePort out_port(const std::shared_ptr<Port>& port, std::vector<WirePort>& moved) {
    WirePort w;
    w.id = export_port(port);
    port->remote = true;
    space().moved_away.insert(w.id);
    if (port->no_senders) w.no_senders = out_right({RightType::kSendOnce, std::move(port->no_senders), 0}, moved);
    if (port->destroyed) w.destroyed = out_right({RightType::kSendOnce, std::move(port->destroyed), 0}, moved);
    std::deque<std::unique_ptr<Message>> queue = std::move(port->queue);
    port->queue.clear();
    for (std::unique_ptr<Message>& message : queue) w.queue.push_back(out_message(*message, moved));
    port->room.notify_all();
    w.srights = port->srights;
    w.mscount = port->mscount;
    w.seqno = port->seqno;
    w.qlimit = port->qlimit;
    w.no_senders_sync = port->no_senders_sync;
    return w;
}

WireMessage out_message(Message& m, std::vector<WirePort>& moved) {
    WireMessage w;
    w.sender = m.sender != 0 ? m.sender : static_cast<std::int32_t>(::getpid());
    w.bytes = std::move(m.bytes);
    w.dest = out_right(std::move(m.dest), moved);
    w.reply = out_right(std::move(m.reply), moved);
    for (Message::Carried& carried : m.carried)
        w.carried.emplace_back(carried.offset, out_right(std::move(carried.right), moved));
    m.carried.clear();
    for (Message::Ool& ool : m.ool) w.ool.emplace_back(ool.offset, std::move(ool.data));
    m.ool.clear();
    return w;
}

std::shared_ptr<Port> live(std::uint64_t id) {
    const auto it = space().by_global.find(id);
    return it == space().by_global.end() ? nullptr : it->second.lock();
}

Right in_right(const WireRight& w) {
    switch (w.type) {
    case RightType::kSend: {
        std::shared_ptr<Port> port = import_port(w.id);
        if (!port->dead) ++port->srights;
        return {RightType::kSend, std::move(port), 0};
    }
    case RightType::kSendOnce: return {RightType::kSendOnce, import_port(w.id), 0};
    case RightType::kReceive: {
        // Only a right listed in Body::moved is a real receive right here.
        std::shared_ptr<Port> port = live(w.id);
        if (!port || port->remote) return {};
        return {RightType::kReceive, std::move(port), 0};
    }
    default: return {RightType::kNone, nullptr, w.id == kDead ? kDead : 0};
    }
}

std::unique_ptr<Message> in_message(const WireMessage& w) {
    auto m = std::make_unique<Message>();
    m->bytes = w.bytes;
    m->sender = w.sender;
    m->dest = in_right(w.dest);
    m->reply = in_right(w.reply);
    for (const auto& [offset, right] : w.carried) m->carried.push_back({offset, in_right(right)});
    for (const auto& [offset, data] : w.ool) m->ool.push_back({offset, data});
    return m;
}

}  // namespace

Packet to_packet(const std::shared_ptr<Port>& dest, Message& message) {
    Body body;
    body.message = out_message(message, body.moved);
    Packet packet;
    packet.kind = Kind::kMessage;
    packet.id = export_port(dest);
    for (const WirePort& w : body.moved) packet.moved.push_back(w.id);
    packet.body = encode(body);
    return packet;
}

void from_packet(const Packet& packet) {
    std::optional<Body> body = decode(packet.body);
    if (!body) return;
    // Receive rights first, so the messages that name them find real ports.
    std::vector<std::shared_ptr<Port>> ports;
    for (const WirePort& w : body->moved) {
        std::shared_ptr<Port> port = import_port(w.id);
        port->remote = false;
        port->dead = false;
        space().moved_away.erase(w.id);
        port->srights += w.srights;
        port->mscount = w.mscount;
        port->seqno = w.seqno;
        port->qlimit = w.qlimit;
        port->no_senders_sync = w.no_senders_sync;
        ports.push_back(std::move(port));
    }
    for (std::size_t i = 0; i < ports.size(); ++i) {
        const WirePort& w = body->moved[i];
        if (w.no_senders.type == RightType::kSendOnce) ports[i]->no_senders = in_right(w.no_senders).port;
        if (w.destroyed.type == RightType::kSendOnce) ports[i]->destroyed = in_right(w.destroyed).port;
        for (const WireMessage& m : w.queue) ports[i]->queue.push_back(in_message(m));
    }
    std::unique_ptr<Message> message = in_message(body->message);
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
