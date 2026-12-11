// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Exception ports for the task, the host and each thread, and the exceptions
// raised into them: a fault or a crash becomes the request the port's behavior
// names, as xnu sends it, and the handler's answer decides what follows.

#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <map>
#include <vector>

#include "generated/abi.h"
#include "ipc_link.h"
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

std::atomic<std::uint32_t> g_armed{0};

// On macOS a faulting thread waits as long as its handler takes. Here raising allocates and locks, and a
// thread that faulted holding malloc's lock would wait forever, so the wait has an end.
std::atomic<int> g_answer_seconds{10};

struct Fault {
    int type = 0;
    std::int64_t codes[2] = {};
    pid_t tid = 0;
    abi::darwin_mcontext64 state{};
    Return result = 0;
};

// Raises one fault at a time on its own thread, which holds no lock the faulting thread might.
struct Raiser {
    sem_t start, done;
    std::atomic<bool> running{false};
    // A raise its thread stopped waiting for is abandoned; the raiser frees itself when that raise ends.
    enum Phase : int { kIdle, kRaising, kAnswered, kAbandoned };
    std::atomic<int> phase{kIdle};
    std::atomic<pid_t> tid{0};  // the raiser's own: a fault there has nothing to raise it
    Fault fault;
};

Raiser& raiser() {
    static Raiser* value = new Raiser;
    return *value;
}

template <typename T>
T load(const std::vector<std::byte>& bytes, std::size_t at) {
    T value;
    std::memcpy(&value, bytes.data() + at, sizeof value);
    return value;
}

constexpr std::int32_t kExcRaise = 2401, kMachExcRaise = 2405;  // then _state and _state_identity
constexpr std::size_t kStateMax = 614;
constexpr std::size_t kAnswerResult = sizeof(Header) + 8;  // after the NDR record

Return raise_to(Lock& lock, const Slot& slot, Name thread, Fault& fault) {
    const auto bits = static_cast<std::uint32_t>(slot.behavior);
    const std::uint32_t behavior = bits & 0x0fffffffu;
    if (behavior < abi::DARWIN_EXCEPTION_DEFAULT || behavior > abi::DARWIN_EXCEPTION_STATE_IDENTITY) {
        return abi::DARWIN_KERN_FAILURE;  // EXCEPTION_IDENTITY_PROTECTED requests aren't built
    }
    const bool wide = (bits & static_cast<std::uint32_t>(abi::DARWIN_MACH_EXCEPTION_CODES)) != 0;
    const bool identity = behavior != abi::DARWIN_EXCEPTION_STATE;
    const bool with_state = behavior != abi::DARWIN_EXCEPTION_DEFAULT;
    const std::int32_t id = (wide ? kMachExcRaise : kExcRaise) + static_cast<std::int32_t>(behavior) - 1;

    auto message = std::make_unique<Message>();
    std::vector<std::byte>& bytes = message->bytes;
    const auto put = [&bytes](const auto value) {
        const std::size_t at = bytes.size();
        bytes.resize(at + sizeof value);
        std::memcpy(bytes.data() + at, &value, sizeof value);
    };
    put(Header{
        static_cast<std::uint32_t>(abi::DARWIN_MACH_MSG_TYPE_COPY_SEND | abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND_ONCE << 8 |
                                   (identity ? abi::DARWIN_MACH_MSGH_BITS_COMPLEX : 0)),
        0, 0, 0, 0, id});
    if (identity) {
        put(std::uint32_t{2});
        for (const Name name : {thread, mach::kTaskPort}) {
            message->carried.push_back({bytes.size(), {RightType::kKernel, nullptr, name}});
            put(std::uint32_t{0});
            put(std::uint32_t{0});
            put(std::uint16_t{0});
            put(static_cast<std::uint8_t>(kPortSend));
            put(static_cast<std::uint8_t>(abi::DARWIN_MACH_MSG_PORT_DESCRIPTOR));
        }
    }
    put(kNdrRecord);
    put(static_cast<std::int32_t>(fault.type));
    put(std::uint32_t{2});
    for (const std::int64_t code : fault.codes) {
        if (wide) {
            put(code);
        } else {
            put(static_cast<std::int32_t>(code));
        }
    }
    if (with_state) {
        std::array<std::uint32_t, kStateMax> words{};
        auto count = static_cast<std::uint32_t>(words.size());
        if (get_state(slot.flavor, words.data(), &count, fault.state) != abi::DARWIN_KERN_SUCCESS) count = 0;
        put(slot.flavor);
        put(count);
        for (std::uint32_t i = 0; i < count; ++i) put(words[i]);
    }
    const auto size = static_cast<std::uint32_t>(bytes.size());
    std::memcpy(bytes.data() + offsetof(Header, size), &size, sizeof size);

    const std::shared_ptr<Port>& port = slot.port;
    if (port->remote && !link::ready()) return abi::DARWIN_KERN_FAILURE;
    ++port->srights;
    message->dest = {RightType::kSend, port, 0};
    const std::shared_ptr<Port> reply = new_port();
    message->reply = {RightType::kSendOnce, reply, 0};
    const bool away = port->remote;
    deliver(port, std::move(message));
    // A handler that dies holding the reply right sends nothing back; its port's end says so instead.
    while (reply->queue.empty()) {
        if (port->dead || (away && !port->remote)) {
            mark_dead(reply);
            return abi::DARWIN_KERN_FAILURE;
        }
        reply->ready.wait_for(lock, std::chrono::milliseconds(100));
    }
    const std::unique_ptr<Message> answer = std::move(reply->queue.front());
    reply->queue.pop_front();
    const std::vector<std::byte>& in = answer->bytes;
    Return result = abi::DARWIN_KERN_FAILURE;
    if (load<Header>(in, 0).id == id + 100 && in.size() >= kAnswerResult + 4) {
        result = load<Return>(in, kAnswerResult);
        if (with_state && result == abi::DARWIN_KERN_SUCCESS && in.size() >= kAnswerResult + 12) {
            const auto flavor = load<std::int32_t>(in, kAnswerResult + 4);
            const auto count = load<std::uint32_t>(in, kAnswerResult + 8);
            if (count <= (in.size() - kAnswerResult - 12) / 4) {
                std::vector<std::uint32_t> words(count);
                if (count != 0) std::memcpy(words.data(), in.data() + kAnswerResult + 12, std::size_t{count} * 4);
                set_state(flavor, words.data(), count, fault.state);
            }
        }
    }
    release(*answer);
    mark_dead(reply);
    return result;
}

Return triage(Fault& fault) {
    Lock lock(space().mutex);
    // A name made here only for the request goes with it: the thread never asked for one.
    const Name named = mach::find_thread_port(fault.tid);
    const Name thread = named != 0 ? named : mach::thread_port(fault.tid);
    // Copies, so a handler that changes the ports while it runs doesn't change this order.
    const auto type = static_cast<std::size_t>(fault.type);
    std::vector<Slot> order;
    if (const auto it = targets().threads.find(thread); it != targets().threads.end()) {
        order.push_back(it->second[type]);
    }
    order.push_back(targets().task[type]);
    order.push_back(targets().host[type]);
    Return result = abi::DARWIN_KERN_FAILURE;
    for (const Slot& slot : order) {
        if (!slot.port || slot.port->dead) continue;
        result = raise_to(lock, slot, thread, fault);
        if (result == abi::DARWIN_KERN_SUCCESS) break;
    }
    if (named == 0) mach::forget_thread_port(fault.tid);
    return result == abi::DARWIN_KERN_SUCCESS ? result : abi::DARWIN_KERN_FAILURE;
}

void* raise_loop(void*) {
    Raiser& r = raiser();
    r.tid.store(gettid(), std::memory_order_release);
    // A fault here still reaches the crash handlers; blocked, the kernel would kill the process unreported.
    sigset_t faults;
    sigemptyset(&faults);
    for (const int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP}) sigaddset(&faults, sig);
    pthread_sigmask(SIG_UNBLOCK, &faults, nullptr);
    for (;;) {
        while (sem_wait(&r.start) != 0) {
        }
        r.fault.result = triage(r.fault);
        int raising = Raiser::kRaising;
        if (r.phase.compare_exchange_strong(raising, Raiser::kAnswered, std::memory_order_acq_rel)) {
            sem_post(&r.done);
        } else {
            r.phase.store(Raiser::kIdle, std::memory_order_release);
        }
    }
}

void start_raiser() {
    Raiser& r = raiser();
    if (r.running.load(std::memory_order_acquire)) return;
    sem_init(&r.start, 0, 0);
    sem_init(&r.done, 0, 0);
    r.phase.store(Raiser::kIdle, std::memory_order_relaxed);
    // Started with every signal blocked, so none meant for the process lands here.
    sigset_t all, saved;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &saved);
    pthread_t thread;
    const bool started = pthread_create(&thread, nullptr, raise_loop, nullptr) == 0;
    pthread_sigmask(SIG_SETMASK, &saved, nullptr);
    if (!started) return;
    pthread_setname_np(thread, "nightcap-exc");
    pthread_detach(thread);
    r.running.store(true, std::memory_order_release);
}

void after_fork_child() {
    raiser().running.store(false, std::memory_order_relaxed);
    if (g_armed.load(std::memory_order_relaxed) != 0) start_raiser();
}

// Needs space().mutex.
void rearm() {
    std::uint32_t armed = 0;
    const auto add = [&armed](const Slots& slots) {
        for (std::uint32_t i = 1; i < abi::DARWIN_EXC_TYPES_COUNT; ++i) {
            if (slots[i].port) armed |= 1u << i;
        }
    };
    add(targets().task);
    add(targets().host);
    for (const auto& [name, slots] : targets().threads) add(slots);
    g_armed.store(armed, std::memory_order_release);
    if (armed == 0) return;
    static const int registered = pthread_atfork(nullptr, nullptr, after_fork_child);
    (void)registered;
    start_raiser();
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
    rearm();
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

namespace nightcap::darwin::mach {

void drop_thread_exception_ports(Name thread) {
    ipc::Lock lock(ipc::space().mutex);
    const auto it = ipc::targets().threads.find(thread);
    if (it == ipc::targets().threads.end()) return;
    ipc::Slots slots = std::move(it->second);
    ipc::targets().threads.erase(it);
    for (ipc::Slot& slot : slots) {
        if (slot.port) ipc::release({ipc::RightType::kSend, std::move(slot.port), 0});
    }
    ipc::rearm();
}

void set_exception_answer_wait(int seconds) { ipc::g_answer_seconds.store(seconds, std::memory_order_relaxed); }

bool exception_armed(int type) {
    return type > 0 && type < abi::DARWIN_EXC_TYPES_COUNT &&
           (ipc::g_armed.load(std::memory_order_acquire) & 1u << type) != 0;
}

Return raise_exception(int type, std::int64_t code, std::int64_t subcode, abi::darwin_mcontext64& state) {
    ipc::Raiser& r = ipc::raiser();
    if (!exception_armed(type) || !r.running.load(std::memory_order_acquire) ||
        r.tid.load(std::memory_order_acquire) == gettid()) {
        return abi::DARWIN_KERN_FAILURE;
    }
    timespec deadline{};
    clock_gettime(CLOCK_MONOTONIC, &deadline);
    deadline.tv_sec += ipc::g_answer_seconds.load(std::memory_order_relaxed);
    // Another thread's fault is out: wait for it, as long as this one would wait for its own.
    for (int idle = ipc::Raiser::kIdle;
         !r.phase.compare_exchange_weak(idle, ipc::Raiser::kRaising, std::memory_order_acq_rel);
         idle = ipc::Raiser::kIdle) {
        timespec now{};
        clock_gettime(CLOCK_MONOTONIC, &now);
        const bool late =
            now.tv_sec > deadline.tv_sec || (now.tv_sec == deadline.tv_sec && now.tv_nsec >= deadline.tv_nsec);
        if (late) return abi::DARWIN_KERN_FAILURE;
        const timespec pause{0, 1'000'000};
        nanosleep(&pause, nullptr);
    }
    r.fault.type = type;
    r.fault.codes[0] = code;
    r.fault.codes[1] = subcode;
    r.fault.tid = gettid();
    r.fault.state = state;
    sem_post(&r.start);
    while (sem_clockwait(&r.done, CLOCK_MONOTONIC, &deadline) != 0) {
        if (errno == EINTR) continue;
        int raising = ipc::Raiser::kRaising;
        if (r.phase.compare_exchange_strong(raising, ipc::Raiser::kAbandoned, std::memory_order_acq_rel)) {
            return abi::DARWIN_KERN_FAILURE;
        }
        // Answered as the wait ran out: its post is on the way.
        while (sem_wait(&r.done) != 0) {
        }
        break;
    }
    const Return result = r.fault.result;
    if (result == abi::DARWIN_KERN_SUCCESS) state = r.fault.state;
    r.phase.store(ipc::Raiser::kIdle, std::memory_order_release);
    return result;
}

}
