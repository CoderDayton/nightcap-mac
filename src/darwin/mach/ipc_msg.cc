// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// mach_msg over the in-process ports. Ports to kernel objects (task, host,
// threads) are not queues: a message to one fails with MACH_SEND_INVALID_DEST,
// since nothing in the client sends MIG requests to them directly.

#include <sys/mman.h>
#include <unistd.h>

#include <chrono>
#include <cstring>
#include <map>
#include <optional>

#include "generated/abi.h"
#include "ipc_link.h"
#include "ipc_port.h"
#include "ipc_watch.h"
#include "registry.h"

namespace nightcap::darwin::ipc {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t kBody = sizeof(Header);
constexpr std::size_t kPortDescriptor = 12, kOtherDescriptor = 16;

std::uint32_t load32(const std::byte* p) {
    std::uint32_t value;
    std::memcpy(&value, p, sizeof value);
    return value;
}

void store32(std::byte* p, std::uint32_t value) { std::memcpy(p, &value, sizeof value); }

bool send_disposition(std::uint32_t d) {
    return d >= abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND && d <= abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND_ONCE;
}

bool port_disposition(std::uint32_t d) {
    return d >= abi::DARWIN_MACH_MSG_TYPE_MOVE_RECEIVE && d <= abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND_ONCE;
}

std::uint32_t received(std::uint32_t d) {
    if (d == abi::DARWIN_MACH_MSG_TYPE_MOVE_RECEIVE) return kPortReceive;
    if (d == abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND_ONCE || d == abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND_ONCE) {
        return kPortSendOnce;
    }
    return kPortSend;
}

std::uint32_t received(const Right& right) {
    switch (right.type) {
    case RightType::kReceive: return kPortReceive;
    case RightType::kSendOnce: return kPortSendOnce;
    case RightType::kSend:
    case RightType::kKernel: return kPortSend;
    case RightType::kNone: return right.kernel != 0 ? kPortSend : 0;
    }
    return 0;
}

struct Descriptor {
    std::size_t offset;
    std::uint32_t type;
};

// Splits the body of a complex message into descriptors, or fails as xnu does.
Return parse(const std::vector<std::byte>& bytes, std::vector<Descriptor>& out) {
    if (bytes.size() < kBody + 4) return abi::DARWIN_MACH_SEND_MSG_TOO_SMALL;
    const std::uint32_t count = load32(bytes.data() + kBody);
    std::size_t at = kBody + 4;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (at + kPortDescriptor > bytes.size()) return abi::DARWIN_MACH_SEND_MSG_TOO_SMALL;
        const auto type = static_cast<std::uint32_t>(bytes[at + 11]);
        const std::size_t size = type == abi::DARWIN_MACH_MSG_PORT_DESCRIPTOR ? kPortDescriptor : kOtherDescriptor;
        if (type != abi::DARWIN_MACH_MSG_PORT_DESCRIPTOR && type != abi::DARWIN_MACH_MSG_OOL_DESCRIPTOR &&
            type != abi::DARWIN_MACH_MSG_OOL_VOLATILE_DESCRIPTOR) {
            return abi::DARWIN_MACH_SEND_INVALID_TYPE;
        }
        if (at + size > bytes.size()) return abi::DARWIN_MACH_SEND_MSG_TOO_SMALL;
        if (type == abi::DARWIN_MACH_MSG_PORT_DESCRIPTOR &&
            !port_disposition(static_cast<std::uint32_t>(bytes[at + 10]))) {
            return abi::DARWIN_MACH_SEND_INVALID_TYPE;
        }
        out.push_back({at, type});
        at += size;
    }
    return abi::DARWIN_MACH_MSG_SUCCESS;
}

// Checks every right the message names, before any of them is taken.
Return check(const Header& header, const std::vector<std::byte>& bytes, const std::vector<Descriptor>& descriptors) {
    std::map<Name, std::uint32_t> used;
    const std::uint32_t remote = header.bits & 0x1f, local = header.bits >> 8 & 0x1f;
    if (!send_disposition(remote)) return abi::DARWIN_MACH_SEND_INVALID_HEADER;
    const Entry* dest = find(header.remote);
    if (dest == nullptr || !dest->port || dest->port->dead || dest->port->served ||
        !can_take(header.remote, remote, used[header.remote])) {
        return abi::DARWIN_MACH_SEND_INVALID_DEST;
    }
    if (header.local != 0 && header.local != kDead) {
        if (!send_disposition(local) || !can_take(header.local, local, used[header.local])) {
            return abi::DARWIN_MACH_SEND_INVALID_REPLY;
        }
    }
    for (const Descriptor& d : descriptors) {
        if (d.type != abi::DARWIN_MACH_MSG_PORT_DESCRIPTOR) continue;
        const Name name = load32(bytes.data() + d.offset);
        if (!can_take(name, static_cast<std::uint32_t>(bytes[d.offset + 10]), used[name])) {
            return abi::DARWIN_MACH_SEND_INVALID_RIGHT;
        }
    }
    return abi::DARWIN_MACH_MSG_SUCCESS;
}

Return send(Header* msg, std::uint32_t option, std::uint32_t size, std::uint32_t timeout) {
    if (size < kBody || size % 4 != 0) return abi::DARWIN_MACH_SEND_MSG_TOO_SMALL;
    auto message = std::make_unique<Message>();
    message->bytes.resize(size);
    std::memcpy(message->bytes.data(), msg, size);
    Header header;
    std::memcpy(&header, message->bytes.data(), sizeof header);
    std::vector<Descriptor> descriptors;
    if ((header.bits & abi::DARWIN_MACH_MSGH_BITS_COMPLEX) != 0) {
        if (const Return error = parse(message->bytes, descriptors); error != 0) return error;
    }
    const std::optional<Clock::time_point> deadline =
        (option & abi::DARWIN_MACH_SEND_TIMEOUT) != 0 ? std::optional(Clock::now() + std::chrono::milliseconds(timeout))
                                                      : std::nullopt;
    Lock lock(space().mutex);
    for (;;) {
        if (const Return error = check(header, message->bytes, descriptors); error != 0) return error;
        const std::shared_ptr<Port> port = find(header.remote)->port;
        // Send-once messages, like the kernel's, are never held back by the queue limit.
        const std::uint32_t remote = header.bits & 0x1f;
        const bool once =
            remote == abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND_ONCE || remote == abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND_ONCE;
        // Another process holds the queue, and enforces no limit on remote senders.
        if (port->remote) {
            if (!link::ready()) return abi::DARWIN_MACH_SEND_INVALID_DEST;
            break;
        }
        if (once || port->queue.size() < port->qlimit) break;
        if (!deadline) {
            port->room.wait(lock);
        } else if (port->room.wait_until(lock, *deadline) == std::cv_status::timeout && Clock::now() >= *deadline) {
            return abi::DARWIN_MACH_SEND_TIMED_OUT;
        }
    }
    // Header rights first: a descriptor may move the dest name's last reference.
    const std::shared_ptr<Port> port = find(header.remote)->port;
    message->dest = take(header.remote, header.bits & 0x1f);
    if (header.local != 0) message->reply = take(header.local, header.bits >> 8 & 0x1f);
    // OOL data is copied now; the receiver gets fresh pages.
    for (const Descriptor& d : descriptors) {
        std::byte* field = message->bytes.data() + d.offset;
        if (d.type == abi::DARWIN_MACH_MSG_PORT_DESCRIPTOR) {
            const auto disposition = static_cast<std::uint32_t>(field[10]);
            message->carried.push_back({d.offset, take(load32(field), disposition)});
            field[10] = static_cast<std::byte>(received(disposition));
            store32(field, 0);
            continue;
        }
        std::uintptr_t address;
        std::memcpy(&address, field, sizeof address);
        const std::uint32_t length = load32(field + 12);
        Message::Ool ool{d.offset, std::vector<std::byte>(length)};
        if (length != 0) std::memcpy(ool.data.data(), reinterpret_cast<const void*>(address), length);
        if (field[8] != std::byte{0} && length != 0) {
            const auto page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
            const std::uintptr_t start = address & ~(page - 1);
            munmap(reinterpret_cast<void*>(start), (address + length + page - 1 - start) & ~(page - 1));
        }
        message->ool.push_back(std::move(ool));
    }
    header.size = size;
    std::memcpy(message->bytes.data(), &header, sizeof header);
    deliver(port, std::move(message));
    return abi::DARWIN_MACH_MSG_SUCCESS;
}

// sizeof each trailer by MACH_RCV_TRAILER_ELEMENTS: null, seqno, sender, audit, ctx; av and the rest get the max.
std::uint32_t trailer_size(std::uint32_t elements) {
    constexpr std::uint32_t kSizes[] = {8, 12, 20, 52, 60};
    return elements < 5 ? kSizes[elements] : static_cast<std::uint32_t>(abi::DARWIN_MAX_TRAILER_SIZE);
}

void write_trailer(std::byte* at, std::uint32_t size, std::uint32_t seqno, std::int32_t sender) {
    std::uint32_t words[17] = {};
    words[0] = abi::DARWIN_MACH_MSG_TRAILER_FORMAT_0;
    words[1] = size;
    words[2] = seqno;
    words[3] = geteuid();  // security token
    words[4] = getegid();
    // audit token: auid, euid, egid, ruid, rgid, pid, asid, pidversion
    const std::uint32_t audit[8] = {getuid(), geteuid(), getegid(),
                                    getuid(), getgid(),  static_cast<std::uint32_t>(sender != 0 ? sender : getpid()),
                                    0,        0};
    std::memcpy(words + 5, audit, sizeof audit);
    std::memcpy(at, words, size);
}

// The port to take a message from, or why there is none.
struct Source {
    std::shared_ptr<Port> port;
    std::shared_ptr<PortSet> set;
};

Return receive(Header* msg, std::uint32_t option, std::uint32_t size, Name name, std::uint32_t timeout) {
    if ((option >> 28 & 0xf) != abi::DARWIN_MACH_MSG_TRAILER_FORMAT_0) return abi::DARWIN_MACH_RCV_INVALID_TRAILER;
    const std::uint32_t trailer = trailer_size(option >> 24 & 0xf);
    const std::optional<Clock::time_point> deadline =
        (option & abi::DARWIN_MACH_RCV_TIMEOUT) != 0 ? std::optional(Clock::now() + std::chrono::milliseconds(timeout))
                                                     : std::nullopt;
    if (deadline && timeout == 0) link::catch_up();
    Lock lock(space().mutex);
    Source source;
    if (const Entry* entry = find(name); entry != nullptr && entry->set) {
        source.set = entry->set;
    } else if (entry != nullptr && entry->receive) {
        if (entry->port->set) return abi::DARWIN_MACH_RCV_IN_SET;
        source.port = entry->port;
    } else {
        return abi::DARWIN_MACH_RCV_INVALID_NAME;
    }
    std::shared_ptr<Port> from;
    for (;;) {
        if (source.set) {
            if (source.set->dead) return abi::DARWIN_MACH_RCV_PORT_DIED;
            for (const std::shared_ptr<Port>& member : source.set->members) {
                if (!member->queue.empty()) {
                    from = member;
                    break;
                }
            }
        } else {
            if (source.port->dead || !source.port->in_space) return abi::DARWIN_MACH_RCV_PORT_DIED;
            if (source.port->set) return abi::DARWIN_MACH_RCV_PORT_CHANGED;
            if (!source.port->queue.empty()) from = source.port;
        }
        if (from) break;
        std::condition_variable& ready = source.set ? source.set->ready : source.port->ready;
        if (!deadline) {
            ready.wait(lock);
        } else if (ready.wait_until(lock, *deadline) == std::cv_status::timeout) {
            return abi::DARWIN_MACH_RCV_TIMED_OUT;
        }
    }
    Message& message = *from->queue.front();
    const auto length = static_cast<std::uint32_t>(message.bytes.size());
    if (size < length + trailer) {
        if ((option & abi::DARWIN_MACH_RCV_LARGE) != 0) {
            msg->size = length;
            return abi::DARWIN_MACH_RCV_TOO_LARGE;
        }
        std::unique_ptr<Message> dropped = std::move(from->queue.front());
        from->queue.pop_front();
        from->room.notify_one();
        release(*dropped);
        return abi::DARWIN_MACH_RCV_TOO_LARGE;
    }
    std::unique_ptr<Message> taken = std::move(from->queue.front());
    from->queue.pop_front();
    from->room.notify_one();
    Header header;
    std::memcpy(&header, taken->bytes.data(), sizeof header);
    const std::uint32_t reply_type = received(taken->reply);
    const std::uint32_t dest_type = taken->dest.type == RightType::kSend ? kPortSend : kPortSendOnce;
    header.remote = give(std::move(taken->reply));
    header.local = from->name;
    header.bits = (header.bits & abi::DARWIN_MACH_MSGH_BITS_COMPLEX) | reply_type | dest_type << 8;
    header.voucher = 0;
    header.size = length;
    for (Message::Carried& carried : taken->carried) {
        store32(taken->bytes.data() + carried.offset, give(std::move(carried.right)));
    }
    taken->carried.clear();
    for (Message::Ool& ool : taken->ool) {
        std::uintptr_t address = 0;
        if (!ool.data.empty() && mach::allocate_pages(&address, ool.data.size(), true) == 0) {
            std::memcpy(reinterpret_cast<void*>(address), ool.data.data(), ool.data.size());
        }
        std::memcpy(taken->bytes.data() + ool.offset, &address, sizeof address);
        taken->bytes[ool.offset + 8] = std::byte{0};
    }
    std::memcpy(taken->bytes.data(), &header, sizeof header);
    std::memcpy(msg, taken->bytes.data(), length);
    write_trailer(reinterpret_cast<std::byte*>(msg) + length, trailer, from->seqno++, taken->sender);
    if (taken->dest.type == RightType::kSend) release(std::move(taken->dest));
    return abi::DARWIN_MACH_MSG_SUCCESS;
}

Return darwin_mach_msg(Header* msg, std::uint32_t option, std::uint32_t send_size, std::uint32_t rcv_size,
                       Name rcv_name, std::uint32_t timeout, Name) {
    if ((option & abi::DARWIN_MACH_SEND_MSG) != 0) {
        if (const Return error = send(msg, option, send_size, timeout); error != 0) return error;
    }
    if ((option & abi::DARWIN_MACH_RCV_MSG) != 0) return receive(msg, option, rcv_size, rcv_name, timeout);
    return abi::DARWIN_MACH_MSG_SUCCESS;
}

// Drops one right a received (or unsent) message names, as libsyscall's mach_msg_destroy does.
void destroy_name(Name name, std::uint32_t type) {
    if (name == 0 || name == kDead) return;
    switch (type) {
    case kPortReceive: mod_refs(name, abi::DARWIN_MACH_PORT_RIGHT_RECEIVE, -1); break;
    case kPortSend:
        if (!is_kernel(name)) mod_refs(name, abi::DARWIN_MACH_PORT_RIGHT_SEND, -1);
        break;
    case kPortSendOnce: mod_refs(name, abi::DARWIN_MACH_PORT_RIGHT_SEND_ONCE, -1); break;
    default: break;  // COPY_SEND, MAKE_SEND and MAKE_SEND_ONCE hold nothing yet
    }
}

void darwin_mach_msg_destroy(Header* msg) {
    Lock lock(space().mutex);
    destroy_name(msg->remote, msg->bits & 0x1f);
    if ((msg->bits & abi::DARWIN_MACH_MSGH_BITS_COMPLEX) == 0) return;
    auto* bytes = reinterpret_cast<std::byte*>(msg);
    const std::uint32_t count = load32(bytes + kBody);
    std::size_t at = kBody + 4;
    for (std::uint32_t i = 0; i < count && at + kPortDescriptor <= msg->size; ++i) {
        const auto type = static_cast<std::uint32_t>(bytes[at + 11]);
        if (type == abi::DARWIN_MACH_MSG_PORT_DESCRIPTOR) {
            destroy_name(load32(bytes + at), static_cast<std::uint32_t>(bytes[at + 10]));
            at += kPortDescriptor;
            continue;
        }
        if (type == abi::DARWIN_MACH_MSG_OOL_DESCRIPTOR || type == abi::DARWIN_MACH_MSG_OOL_VOLATILE_DESCRIPTOR) {
            std::uintptr_t address;
            std::memcpy(&address, bytes + at, sizeof address);
            const std::uint32_t length = load32(bytes + at + 12);
            if (address != 0 && length != 0) {
                const auto page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
                munmap(reinterpret_cast<void*>(address & ~(page - 1)),
                       (address % page + length + page - 1) & ~(page - 1));
            }
        }
        at += kOtherDescriptor;
    }
}

}  // namespace

void register_messages(loader::HostLibrary& library) {
    define(library, "_mach_msg", &darwin_mach_msg);
    define(library, "_mach_msg_destroy", &darwin_mach_msg_destroy);
}

}  // namespace nightcap::darwin::ipc
