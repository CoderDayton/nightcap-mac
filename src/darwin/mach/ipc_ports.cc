// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// The IPC space: moving rights in and out of it, port death and the
// notifications that follow from it.

#include <unistd.h>

#include <cstring>
#include <utility>

#include "generated/abi.h"
#include "ipc_link.h"
#include "ipc_port.h"

namespace nightcap::darwin::ipc {
namespace {

struct [[gnu::packed]] NameBody {
    std::uint64_t ndr;
    Name name;
};

// Dropping a name cancels its dead-name request with a port-deleted notification.
void cancel_request(Name name, Entry& entry) {
    if (!entry.dead_request) return;
    const NameBody body{kNdrRecord, name};
    notify({RightType::kSendOnce, std::move(entry.dead_request), 0}, abi::DARWIN_MACH_NOTIFY_PORT_DELETED, &body,
           sizeof body);
}

}  // namespace

// Never destroyed: threads may still call in while the process exits.
Space& space() {
    static Space* value = new Space;
    return *value;
}

Entry* find(Name name) {
    const auto it = space().names.find(name);
    return it == space().names.end() ? nullptr : &it->second;
}

Name new_name(Entry entry, mach::Kind kind) {
    const Name name = mach::add_name(kind);
    if (name != 0) space().names.emplace(name, std::move(entry));
    return name;
}

void erase(Name name) {
    if (Entry* entry = find(name)) cancel_request(name, *entry);
    space().names.erase(name);
    mach::drop_name(name);
}

std::shared_ptr<Port> new_port() { return std::make_shared<Port>(); }

// The creator's pid in the high half, so a port's first home needs no table.
std::uint64_t export_port(const std::shared_ptr<Port>& port) {
    if (port->id == 0) {
        port->id = static_cast<std::uint64_t>(::getpid()) << 32 | ++space().serial;
        space().by_global[port->id] = port;
    }
    return port->id;
}

std::shared_ptr<Port> import_port(std::uint64_t id) {
    std::weak_ptr<Port>& slot = space().by_global[id];
    if (std::shared_ptr<Port> port = slot.lock()) return port;
    auto port = new_port();
    port->id = id;
    // One of ours that is gone, rather than one that moved on, is a dead name.
    const bool ours = id >> 32 == static_cast<std::uint64_t>(::getpid());
    if (ours && !space().moved_away.contains(id)) {
        port->dead = true;
    } else {
        port->remote = true;
    }
    slot = port;
    return port;
}

bool is_kernel(Name name) {
    const std::optional<mach::Port> port = mach::find_port(name);
    return port && port->kind != mach::Kind::kRight && port->kind != mach::Kind::kPortSet;
}

bool can_take(Name name, std::uint32_t disposition, std::uint32_t& used) {
    if (name == 0 || name == kDead) return true;
    if (disposition >= abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND && disposition <= abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND &&
        disposition != abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND_ONCE && is_kernel(name)) {
        return true;
    }
    const Entry* entry = find(name);
    if (entry == nullptr || entry->set) return false;
    switch (disposition) {
    case abi::DARWIN_MACH_MSG_TYPE_MOVE_RECEIVE:
        if (!entry->receive || used != 0) return false;
        used = 1u << 31;
        return true;
    case abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND:
        if (entry->send <= (used & ~(1u << 31))) return false;
        ++used;
        return true;
    case abi::DARWIN_MACH_MSG_TYPE_COPY_SEND: return entry->send > (used & ~(1u << 31));
    case abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND:
    case abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND_ONCE: return entry->receive && (used & (1u << 31)) == 0;
    case abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND_ONCE:
        if (!entry->send_once || used != 0) return false;
        used = 1;
        return true;
    default: return false;
    }
}

Right take(Name name, std::uint32_t disposition) {
    if (name == 0 || name == kDead) return {RightType::kNone, nullptr, name};
    Entry* entry = find(name);
    if (entry == nullptr) return {RightType::kKernel, nullptr, name};
    const std::shared_ptr<Port> port = entry->port;
    Right out{RightType::kSend, port, 0};
    switch (disposition) {
    case abi::DARWIN_MACH_MSG_TYPE_MOVE_RECEIVE:
        out.type = RightType::kReceive;
        leave_set(*port);
        entry->receive = false;
        port->in_space = false;
        wake(port->wakers);
        break;
    case abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND:
        // The name's own count moves with its last reference.
        if (--entry->send > 0 && port) ++port->srights;
        break;
    case abi::DARWIN_MACH_MSG_TYPE_COPY_SEND:
        if (port) ++port->srights;
        break;
    case abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND:
        ++port->mscount;
        ++port->srights;
        break;
    case abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND_ONCE: out.type = RightType::kSendOnce; break;
    case abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND_ONCE:
        out.type = RightType::kSendOnce;
        entry->send_once = false;
        break;
    default: return {};
    }
    if (!entry->receive && !entry->send_once && entry->send == 0) {
        if (port && port->name == name) port->name = 0;
        erase(name);
    }
    return out;
}

Name give(Right right) {
    const std::shared_ptr<Port>& port = right.port;
    switch (right.type) {
    case RightType::kNone:
    case RightType::kKernel: return right.kernel;
    case RightType::kSend: {
        if (!port || port->dead) return kDead;
        if (port->name != 0) {
            Entry& entry = *find(port->name);
            if (entry.send++ > 0) --port->srights;
            return port->name;
        }
        const Name name = new_name({port, nullptr, false, false, 1, nullptr});
        if (name == 0) {
            release(std::move(right));
            return kDead;
        }
        port->name = name;
        return name;
    }
    case RightType::kSendOnce: {
        if (!port || port->dead) return kDead;
        const Name name = new_name({port, nullptr, false, true, 0, nullptr});
        if (name == 0) release(std::move(right));
        return name == 0 ? kDead : name;
    }
    case RightType::kReceive: {
        port->in_space = true;
        if (port->name != 0) {
            find(port->name)->receive = true;
            return port->name;
        }
        port->name = new_name({port, nullptr, true, false, 0, nullptr});
        return port->name;
    }
    }
    return 0;
}

void check_no_senders(const std::shared_ptr<Port>& port) {
    if (port->dead || port->srights != 0) return;
    if (port->remote) {
        if (port->counted) {
            port->counted = false;
            link::release_home(port->id, 1);
        }
        return;
    }
    if (!port->no_senders) return;
    struct [[gnu::packed]] {
        std::uint64_t ndr;
        std::uint32_t count;
    } body{kNdrRecord, port->mscount};
    notify({RightType::kSendOnce, std::move(port->no_senders), 0}, abi::DARWIN_MACH_NOTIFY_NO_SENDERS, &body,
           sizeof body);
}

void release(Right right) {
    switch (right.type) {
    case RightType::kSend:
        if (right.port && !right.port->dead) {
            --right.port->srights;
            check_no_senders(right.port);
        }
        break;
    case RightType::kSendOnce:
        if (right.port && !right.port->dead) notify(std::move(right), abi::DARWIN_MACH_NOTIFY_SEND_ONCE, nullptr, 0);
        break;
    case RightType::kReceive: destroy_receive(right.port); break;
    default: break;
    }
}

void release(Message& message) {
    if (message.dest.type == RightType::kSend) release(std::move(message.dest));
    release(std::move(message.reply));
    for (Message::Carried& carried : message.carried) release(std::move(carried.right));
    message.carried.clear();
}

void deliver(const std::shared_ptr<Port>& port, std::unique_ptr<Message> message) {
    if (!port || port->dead) {
        release(*message);
        return;
    }
    if (port->remote) {
        link::forward(port, std::move(message));
        return;
    }
    port->queue.push_back(std::move(message));
    port->ready.notify_all();
    wake(port->wakers);
    if (port->set) {
        port->set->ready.notify_all();
        wake(port->set->wakers);
    }
}

void notify(Right send_once, std::int32_t id, const void* body, std::size_t size) {
    auto message = std::make_unique<Message>();
    message->bytes.resize(sizeof(Header) + size);
    const Header header{kPortSendOnce, static_cast<std::uint32_t>(message->bytes.size()), 0, 0, 0, id};
    std::memcpy(message->bytes.data(), &header, sizeof header);
    if (size != 0) std::memcpy(message->bytes.data() + sizeof header, body, size);
    message->dest = {RightType::kNone, nullptr, 0};
    deliver(send_once.port, std::move(message));
}

void leave_set(Port& port) {
    if (!port.set) return;
    std::erase_if(port.set->members, [&](const std::shared_ptr<Port>& p) { return p.get() == &port; });
    port.set.reset();
    ++port.generation;
    port.ready.notify_all();
}

void destroy_receive(const std::shared_ptr<Port>& port) {
    wake(port->wakers);
    if (port->destroyed) {
        // The receive right goes to the requester instead (mach_port_destroyed_notification_t).
        auto message = std::make_unique<Message>();
        message->bytes.resize(40);
        const Header header{
            kPortSendOnce | abi::DARWIN_MACH_MSGH_BITS_COMPLEX, 40, 0, 0, 0, abi::DARWIN_MACH_NOTIFY_PORT_DESTROYED};
        std::memcpy(message->bytes.data(), &header, sizeof header);
        const std::uint32_t body[4] = {1, 0, 0, kPortReceive << 16};
        std::memcpy(message->bytes.data() + sizeof header, body, sizeof body);
        message->carried.push_back({28, {RightType::kReceive, port, 0}});
        const std::shared_ptr<Port> target = std::move(port->destroyed);
        if (port->id != 0) link::watch_destroyed(port->id, 0);  // the request is used up
        deliver(target, std::move(message));
        return;
    }
    mark_dead(port);
}

void mark_dead(const std::shared_ptr<Port>& port) {
    wake(port->wakers);
    if (!port->remote && port->id != 0 && link::ready()) link::port_died(port->id);
    port->dead = true;
    port->counted = false;
    leave_set(*port);
    port->ready.notify_all();
    port->room.notify_all();
    if (port->no_senders) release({RightType::kSendOnce, std::move(port->no_senders), 0});
    port->name = 0;
    std::vector<Name> emptied;
    std::vector<std::pair<Name, std::shared_ptr<Port>>> requests;
    for (auto& [name, entry] : space().names) {
        if (entry.port != port) continue;
        entry.port.reset();
        entry.receive = false;
        if (entry.send_once) entry.send = 1;
        entry.send_once = false;
        if (entry.dead_request) {
            ++entry.send;
            requests.emplace_back(name, std::move(entry.dead_request));
        }
        if (entry.send == 0) emptied.push_back(name);
    }
    for (const Name name : emptied) erase(name);
    for (auto& [name, request] : requests) {
        const NameBody body{kNdrRecord, name};
        notify({RightType::kSendOnce, std::move(request), 0}, abi::DARWIN_MACH_NOTIFY_DEAD_NAME, &body, sizeof body);
    }
    std::deque<std::unique_ptr<Message>> queue = std::move(port->queue);
    for (std::unique_ptr<Message>& message : queue) release(*message);
}

}  // namespace nightcap::darwin::ipc
