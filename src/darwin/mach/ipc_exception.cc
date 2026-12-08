// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Exception ports for the task, the host and each thread, and thread_get_state.
// Nothing raises exceptions into these ports: the client's Crashpad only
// registers its handler here and reads the registration back.

#include <algorithm>
#include <array>
#include <map>
#include <vector>

#include "generated/abi.h"
#include "ipc_port.h"
#include "registry.h"

namespace nightcap::darwin::ipc {
namespace {

// xnu's EXC_MASK_VALID (0x3ffe); the client checks for exactly this.
constexpr std::uint32_t kValidMask =
    abi::DARWIN_EXC_MASK_ALL | abi::DARWIN_EXC_MASK_CRASH | abi::DARWIN_EXC_MASK_CORPSE_NOTIFY;

struct Slot {
    std::shared_ptr<Port> port;  // a send right the slot holds, null for none
    std::int32_t behavior = 0;
    std::int32_t flavor = 0;
};

using Slots = std::array<Slot, abi::DARWIN_EXC_TYPES_COUNT>;

// Guarded by space().mutex. Thread names are never reused, so they key their slots.
struct Targets {
    Slots task, host;
    std::map<Name, Slots> threads;
};

Targets& targets() {
    static Targets* value = new Targets;
    return *value;
}

enum class Target { kTask, kHost, kThread };

Slots* slots(Target target, Name name) {
    switch (target) {
    case Target::kTask: return name == mach::kTaskPort ? &targets().task : nullptr;
    case Target::kHost: return name == mach::kHostPort ? &targets().host : nullptr;
    case Target::kThread: {
        const std::optional<mach::Port> port = mach::find_port(name);
        if (!port || port->kind != mach::Kind::kThread) return nullptr;
        return &targets().threads[name];
    }
    }
    return nullptr;
}

bool valid_behavior(std::int32_t behavior) {
    const std::uint32_t base = static_cast<std::uint32_t>(behavior) & 0x0fffffffu;  // drop MACH_EXCEPTION_* bits
    return base >= abi::DARWIN_EXCEPTION_DEFAULT && base <= abi::DARWIN_EXCEPTION_STATE_IDENTITY + 1;
}

// x86's VALID_THREAD_STATE_FLAVOR: the 32- and 64-bit flavors, NONE, and the AVX and full-state ones.
bool valid_flavor(std::int32_t flavor) { return (flavor >= 1 && flavor <= 13) || (flavor >= 15 && flavor <= 23); }

struct Out {
    std::uint32_t* masks;
    std::uint32_t* count;
    Name* handlers;
    std::int32_t* behaviors;
    std::int32_t* flavors;
};

// Groups the masked slots by handler, as task_get_exception_ports does; each
// handler returned is a new send right for the caller.
void collect(const Slots& from, std::uint32_t mask, const Out& out) {
    const std::uint32_t capacity = std::min<std::uint32_t>(*out.count, abi::DARWIN_EXC_TYPES_COUNT);
    std::uint32_t count = 0;
    std::vector<const Port*> ports;
    for (std::uint32_t i = 1; i < abi::DARWIN_EXC_TYPES_COUNT; ++i) {
        if ((mask & 1u << i) == 0) continue;
        const Slot& slot = from[i];
        std::uint32_t j = 0;
        while (j < count &&
               !(ports[j] == slot.port.get() && out.behaviors[j] == slot.behavior && out.flavors[j] == slot.flavor)) {
            ++j;
        }
        if (j < count) {
            out.masks[j] |= 1u << i;
            continue;
        }
        if (count == capacity) continue;
        ports.push_back(slot.port.get());
        out.masks[count] = 1u << i;
        out.behaviors[count] = slot.behavior;
        out.flavors[count] = slot.flavor;
        if (slot.port && !slot.port->dead) ++slot.port->srights;
        out.handlers[count] = slot.port ? give({RightType::kSend, slot.port, 0}) : 0;
        ++count;
    }
    *out.count = count;
}

Return store(Slots& to, std::uint32_t mask, Name handler, std::int32_t behavior, std::int32_t flavor) {
    std::shared_ptr<Port> port;
    if (handler != 0 && handler != kDead) {
        std::uint32_t used = 0;
        const Entry* entry = find(handler);
        if (entry == nullptr || !can_take(handler, abi::DARWIN_MACH_MSG_TYPE_COPY_SEND, used)) {
            return abi::DARWIN_MACH_SEND_INVALID_RIGHT;  // MIG copyin of new_port
        }
        port = entry->port;
    }
    for (std::uint32_t i = 1; i < abi::DARWIN_EXC_TYPES_COUNT; ++i) {
        if ((mask & 1u << i) == 0) continue;
        Slot old = std::move(to[i]);
        if (port) ++port->srights;
        to[i] = {port, behavior, flavor};
        if (old.port) release({RightType::kSend, std::move(old.port), 0});
    }
    return abi::DARWIN_KERN_SUCCESS;
}

Return check_args(std::uint32_t mask, std::int32_t behavior, std::int32_t flavor) {
    if ((mask & ~kValidMask) != 0 || !valid_behavior(behavior) || !valid_flavor(flavor)) {
        return abi::DARWIN_KERN_INVALID_ARGUMENT;
    }
    return abi::DARWIN_KERN_SUCCESS;
}

template <Target T>
Return set_ports(Name target, std::uint32_t mask, Name handler, std::int32_t behavior, std::int32_t flavor) {
    Lock lock(space().mutex);
    Slots* to = slots(T, target);
    if (to == nullptr) return abi::DARWIN_MACH_SEND_INVALID_DEST;
    if (const Return error = check_args(mask, behavior, flavor); error != 0) return error;
    return store(*to, mask, handler, behavior, flavor);
}

template <Target T>
Return get_ports(Name target, std::uint32_t mask, std::uint32_t* masks, std::uint32_t* count, Name* handlers,
                 std::int32_t* behaviors, std::int32_t* flavors) {
    Lock lock(space().mutex);
    Slots* from = slots(T, target);
    if (from == nullptr) return abi::DARWIN_MACH_SEND_INVALID_DEST;
    if ((mask & ~kValidMask) != 0 || count == nullptr) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    collect(*from, mask, {masks, count, handlers, behaviors, flavors});
    return abi::DARWIN_KERN_SUCCESS;
}

template <Target T>
Return swap_ports(Name target, std::uint32_t mask, Name handler, std::int32_t behavior, std::int32_t flavor,
                  std::uint32_t* masks, std::uint32_t* count, Name* handlers, std::int32_t* behaviors,
                  std::int32_t* flavors) {
    Lock lock(space().mutex);
    Slots* slots_for = slots(T, target);
    if (slots_for == nullptr) return abi::DARWIN_MACH_SEND_INVALID_DEST;
    if (const Return error = check_args(mask, behavior, flavor); error != 0) return error;
    if (count == nullptr) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (handler != 0 && handler != kDead) {
        std::uint32_t used = 0;
        if (!can_take(handler, abi::DARWIN_MACH_MSG_TYPE_COPY_SEND, used) || find(handler) == nullptr) {
            return abi::DARWIN_MACH_SEND_INVALID_RIGHT;
        }
    }
    collect(*slots_for, mask, {masks, count, handlers, behaviors, flavors});
    return store(*slots_for, mask, handler, behavior, flavor);
}

}  // namespace

void register_exceptions(loader::HostLibrary& library) {
    define(library, "_task_set_exception_ports", &set_ports<Target::kTask>);
    define(library, "_host_set_exception_ports", &set_ports<Target::kHost>);
    define(library, "_thread_set_exception_ports", &set_ports<Target::kThread>);
    define(library, "_task_get_exception_ports", &get_ports<Target::kTask>);
    define(library, "_host_get_exception_ports", &get_ports<Target::kHost>);
    define(library, "_thread_get_exception_ports", &get_ports<Target::kThread>);
    define(library, "_task_swap_exception_ports", &swap_ports<Target::kTask>);
    define(library, "_host_swap_exception_ports", &swap_ports<Target::kHost>);
    define(library, "_thread_swap_exception_ports", &swap_ports<Target::kThread>);
}

}  // namespace nightcap::darwin::ipc
