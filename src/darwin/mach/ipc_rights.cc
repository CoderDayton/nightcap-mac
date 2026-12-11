// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// mach_port_* calls on the in-process IPC space.

#include "generated/abi.h"
#include "ipc_link.h"
#include "ipc_port.h"
#include "registry.h"

namespace nightcap::darwin::ipc {
namespace {

bool valid(Name name) { return name != 0 && name != kDead; }

Return drop_send(Name name, Entry& entry, std::uint32_t count) {
    if (entry.send < count) return abi::DARWIN_KERN_INVALID_VALUE;
    entry.send -= count;
    if (entry.send != 0) return abi::DARWIN_KERN_SUCCESS;
    const std::shared_ptr<Port> port = entry.port;
    if (!entry.receive) {
        if (port) port->name = 0;
        erase(name);
    }
    if (port) {
        --port->srights;
        check_no_senders(port);
    }
    return abi::DARWIN_KERN_SUCCESS;
}

void destroy_set(Name name, Entry& entry) {
    const std::shared_ptr<PortSet> set = entry.set;
    set->dead = true;
    for (const std::shared_ptr<Port>& member : set->members) {
        member->set.reset();
        ++member->generation;
    }
    set->members.clear();
    set->ready.notify_all();
    wake(set->wakers);
    erase(name);
}

Return darwin_mach_port_allocate(Name task, std::uint32_t right, Name* out) {
    if (task != mach::kTaskPort) return abi::DARWIN_KERN_INVALID_TASK;
    if (out == nullptr) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    Lock lock(space().mutex);
    Name name = 0;
    switch (right) {
    case abi::DARWIN_MACH_PORT_RIGHT_RECEIVE: name = give({RightType::kReceive, new_port(), 0}); break;
    case abi::DARWIN_MACH_PORT_RIGHT_PORT_SET: {
        Entry entry;
        entry.set = std::make_shared<PortSet>();
        name = new_name(std::move(entry), mach::Kind::kPortSet);
        break;
    }
    case abi::DARWIN_MACH_PORT_RIGHT_DEAD_NAME: {
        Entry entry;
        entry.send = 1;
        name = new_name(std::move(entry));
        break;
    }
    default: return abi::DARWIN_KERN_INVALID_VALUE;
    }
    if (name == 0) return abi::DARWIN_KERN_NO_SPACE;
    *out = name;
    return abi::DARWIN_KERN_SUCCESS;
}

}  // namespace

Return mod_refs(Name name, std::uint32_t right, std::int32_t delta) {
    Entry* entry = find(name);
    if (entry == nullptr) return abi::DARWIN_KERN_INVALID_NAME;
    if (delta == 0) {
        const bool held = (right == abi::DARWIN_MACH_PORT_RIGHT_RECEIVE && entry->receive) ||
                          (right == abi::DARWIN_MACH_PORT_RIGHT_SEND && entry->port && entry->send > 0) ||
                          (right == abi::DARWIN_MACH_PORT_RIGHT_SEND_ONCE && entry->send_once) ||
                          (right == abi::DARWIN_MACH_PORT_RIGHT_PORT_SET && entry->set) ||
                          (right == abi::DARWIN_MACH_PORT_RIGHT_DEAD_NAME && entry->is_dead());
        return held ? abi::DARWIN_KERN_SUCCESS : abi::DARWIN_KERN_INVALID_RIGHT;
    }
    switch (right) {
    case abi::DARWIN_MACH_PORT_RIGHT_RECEIVE: {
        if (!entry->receive) return abi::DARWIN_KERN_INVALID_RIGHT;
        if (delta != -1) return abi::DARWIN_KERN_INVALID_VALUE;
        const std::shared_ptr<Port> port = entry->port;
        leave_set(*port);
        entry->receive = false;
        port->in_space = false;
        if (entry->send == 0) {
            port->name = 0;
            erase(name);
        }
        destroy_receive(port);
        return abi::DARWIN_KERN_SUCCESS;
    }
    case abi::DARWIN_MACH_PORT_RIGHT_SEND:
        if (!entry->port || entry->send == 0) return abi::DARWIN_KERN_INVALID_RIGHT;
        if (delta > 0) {
            entry->send += static_cast<std::uint32_t>(delta);
            return abi::DARWIN_KERN_SUCCESS;
        }
        return drop_send(name, *entry, static_cast<std::uint32_t>(-delta));
    case abi::DARWIN_MACH_PORT_RIGHT_SEND_ONCE: {
        if (!entry->send_once) return abi::DARWIN_KERN_INVALID_RIGHT;
        if (delta != -1) return abi::DARWIN_KERN_INVALID_VALUE;
        Right right_out = take(name, abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND_ONCE);
        release(std::move(right_out));
        return abi::DARWIN_KERN_SUCCESS;
    }
    case abi::DARWIN_MACH_PORT_RIGHT_PORT_SET:
        if (!entry->set) return abi::DARWIN_KERN_INVALID_RIGHT;
        if (delta != -1) return abi::DARWIN_KERN_INVALID_VALUE;
        destroy_set(name, *entry);
        return abi::DARWIN_KERN_SUCCESS;
    case abi::DARWIN_MACH_PORT_RIGHT_DEAD_NAME:
        if (!entry->is_dead()) return abi::DARWIN_KERN_INVALID_RIGHT;
        if (delta > 0) {
            entry->send += static_cast<std::uint32_t>(delta);
            return abi::DARWIN_KERN_SUCCESS;
        }
        return drop_send(name, *entry, static_cast<std::uint32_t>(-delta));
    default: return abi::DARWIN_KERN_INVALID_VALUE;
    }
}

namespace {

Return darwin_mach_port_mod_refs(Name task, Name name, std::uint32_t right, std::int32_t delta) {
    if (task != mach::kTaskPort) return abi::DARWIN_KERN_INVALID_TASK;
    if (!valid(name)) {
        const bool send = right == abi::DARWIN_MACH_PORT_RIGHT_SEND || right == abi::DARWIN_MACH_PORT_RIGHT_SEND_ONCE;
        return send ? abi::DARWIN_KERN_SUCCESS : abi::DARWIN_KERN_INVALID_VALUE;
    }
    Lock lock(space().mutex);
    return mod_refs(name, right, delta);
}

std::uint32_t received_type(std::uint32_t disposition) {
    switch (disposition) {
    case abi::DARWIN_MACH_MSG_TYPE_MOVE_RECEIVE: return kPortReceive;
    case abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND_ONCE:
    case abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND_ONCE: return kPortSendOnce;
    default: return kPortSend;
    }
}

Return darwin_mach_port_extract_right(Name task, Name name, std::uint32_t disposition, Name* out,
                                      std::uint32_t* out_type) {
    if (task != mach::kTaskPort) return abi::DARWIN_KERN_INVALID_TASK;
    if (out == nullptr || out_type == nullptr) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (disposition < abi::DARWIN_MACH_MSG_TYPE_MOVE_RECEIVE ||
        disposition > abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND_ONCE) {
        return abi::DARWIN_KERN_INVALID_VALUE;
    }
    Lock lock(space().mutex);
    if (!valid(name) || find(name) == nullptr) return abi::DARWIN_KERN_INVALID_NAME;
    std::uint32_t used = 0;
    if (!can_take(name, disposition, used)) return abi::DARWIN_KERN_INVALID_RIGHT;
    // The caller's space is this one, so the right comes straight back in.
    *out = give(take(name, disposition));
    *out_type = received_type(disposition);
    return abi::DARWIN_KERN_SUCCESS;
}

Return darwin_mach_port_insert_member(Name task, Name member, Name set_name) {
    if (task != mach::kTaskPort) return abi::DARWIN_KERN_INVALID_TASK;
    Lock lock(space().mutex);
    Entry* member_entry = find(member);
    Entry* set_entry = find(set_name);
    if (member_entry == nullptr || set_entry == nullptr) return abi::DARWIN_KERN_INVALID_NAME;
    if (!member_entry->receive || !set_entry->set) return abi::DARWIN_KERN_INVALID_RIGHT;
    const std::shared_ptr<Port> port = member_entry->port;
    if (port->set == set_entry->set) return abi::DARWIN_KERN_ALREADY_IN_SET;
    leave_set(*port);  // one set per port here; Darwin allows several
    port->set = set_entry->set;
    port->set->members.push_back(port);
    ++port->generation;
    port->ready.notify_all();
    if (!port->queue.empty()) {
        port->set->ready.notify_all();
        wake(port->set->wakers);
    }
    return abi::DARWIN_KERN_SUCCESS;
}

Return darwin_mach_port_request_notification(Name task, Name name, std::int32_t variant, std::uint32_t sync,
                                             Name notify_name, std::uint32_t notify_type, Name* previous) {
    if (task != mach::kTaskPort) return abi::DARWIN_KERN_INVALID_TASK;
    if (previous == nullptr) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    Lock lock(space().mutex);
    Entry* entry = find(name);
    if (entry == nullptr) return abi::DARWIN_KERN_INVALID_NAME;
    const bool cancel = notify_name == 0;
    if (notify_name == name && notify_type == abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND_ONCE) {
        return abi::DARWIN_KERN_INVALID_ARGUMENT;
    }
    if (!cancel) {
        std::uint32_t used = 0;
        const bool once = notify_type == abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND_ONCE ||
                          notify_type == abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND_ONCE;
        if (!once || !can_take(notify_name, notify_type, used) || is_kernel(notify_name)) {
            return abi::DARWIN_MACH_SEND_INVALID_RIGHT;  // MIG copyin of the notify right
        }
    }
    std::shared_ptr<Port>* slot = nullptr;
    switch (variant) {
    case abi::DARWIN_MACH_NOTIFY_PORT_DESTROYED:
        if (!entry->receive) return abi::DARWIN_KERN_INVALID_RIGHT;
        if (sync != 0) return abi::DARWIN_KERN_INVALID_VALUE;
        slot = &entry->port->destroyed;
        break;
    case abi::DARWIN_MACH_NOTIFY_NO_SENDERS:
        if (!entry->receive) return abi::DARWIN_KERN_INVALID_RIGHT;
        slot = &entry->port->no_senders;
        break;
    case abi::DARWIN_MACH_NOTIFY_DEAD_NAME:
        if (entry->set || (entry->port && entry->send == 0 && !entry->send_once)) return abi::DARWIN_KERN_INVALID_RIGHT;
        if (entry->is_dead() && !cancel) {
            if (sync == 0) return abi::DARWIN_KERN_INVALID_ARGUMENT;
            ++entry->send;  // the notification's reference
            struct [[gnu::packed]] {
                std::uint64_t ndr;
                Name name;
            } body{kNdrRecord, name};
            Right right = take(notify_name, notify_type);
            notify(std::move(right), abi::DARWIN_MACH_NOTIFY_DEAD_NAME, &body, sizeof body);
            *previous = 0;
            return abi::DARWIN_KERN_SUCCESS;
        }
        slot = &entry->dead_request;
        break;
    default: return abi::DARWIN_KERN_INVALID_VALUE;
    }
    const std::shared_ptr<Port> port = entry->port;  // take() below may move entry
    std::shared_ptr<Port> old = std::move(*slot);
    if (!cancel) {
        Right right = take(notify_name, notify_type);
        *slot = std::move(right.port);
    }
    *previous = old ? give({RightType::kSendOnce, std::move(old), 0}) : 0;
    if (variant == abi::DARWIN_MACH_NOTIFY_PORT_DESTROYED && port->id != 0) {
        // The hub hands the right back if this process dies holding it.
        link::watch_destroyed(port->id, port->destroyed ? export_port(port->destroyed) : 0);
    }
    if (variant == abi::DARWIN_MACH_NOTIFY_NO_SENDERS) {
        port->no_senders_sync = sync;
        if (sync <= port->mscount) check_no_senders(port);
    }
    return abi::DARWIN_KERN_SUCCESS;
}

}  // namespace

Return deallocate_name(Name name) {
    Lock lock(space().mutex);
    Entry* entry = find(name);
    if (entry == nullptr) return abi::DARWIN_KERN_INVALID_NAME;
    if (entry->send_once) return mod_refs(name, abi::DARWIN_MACH_PORT_RIGHT_SEND_ONCE, -1);
    if (entry->send == 0) return abi::DARWIN_KERN_INVALID_RIGHT;
    return drop_send(name, *entry, 1);
}

void register_rights(loader::HostLibrary& library) {
    define(library, "_mach_port_allocate", &darwin_mach_port_allocate);
    define(library, "_mach_port_mod_refs", &darwin_mach_port_mod_refs);
    define(library, "_mach_port_extract_right", &darwin_mach_port_extract_right);
    define(library, "_mach_port_insert_member", &darwin_mach_port_insert_member);
    define(library, "_mach_port_request_notification", &darwin_mach_port_request_notification);
}

}  // namespace nightcap::darwin::ipc

namespace nightcap::darwin::mach {

Return deallocate_right(Name name) { return ipc::deallocate_name(name); }

}  // namespace nightcap::darwin::mach
