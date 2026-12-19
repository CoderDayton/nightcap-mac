// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Mach names, semaphores, clocks and VM for the calls the client makes.
// Message passing and port rights are in ipc_*.cc.

#include "mach.h"

#include "nightcap/darwin/memory_report.h"

#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>

#include "generated/abi.h"
#include "nightcap/graphics/pacing.h"
#include "registry.h"

namespace nightcap::darwin::mach {
namespace {

constexpr Name kSystemClock = 0x303;
constexpr Name kCalendarClock = 0x403;

// MACH_PORT_VALID: neither MACH_PORT_NULL nor MACH_PORT_DEAD.
bool valid(Name name) { return name != 0 && name != ~Name{0}; }

// Field 22 of /proc/<id>/stat, counted after the parenthesised command; 0 once the process or thread is gone.
std::uint64_t started(pid_t id) {
    std::ifstream stat("/proc/" + std::to_string(id) + "/stat");
    std::string line;
    std::getline(stat, line);
    const std::size_t end = line.rfind(')');
    if (end == std::string::npos) return 0;
    std::istringstream fields(line.substr(end + 1));
    std::string field;
    for (int i = 3; i < 22 && fields >> field; ++i) {
    }
    std::uint64_t start = 0;
    fields >> start;
    return start;
}

bool stale(const Port& port) { return port.start != 0 && started(port.value) != port.start; }

class Semaphore {
public:
    explicit Semaphore(int count) : count_(count) {}

    // xnu hands a signal straight to a waiting thread; with none, it is kept.
    void signal() {
        std::lock_guard lock(mutex_);
        if (waiting_ > granted_) {
            ++granted_;
            ready_.notify_one();
        } else {
            ++count_;
        }
    }

    // Wakes only the threads waiting now.
    void signal_all() {
        std::lock_guard lock(mutex_);
        granted_ = waiting_;
        ready_.notify_all();
    }

    // Without a timeout, waits for ever. A zero timeout only polls.
    Return wait(const std::chrono::nanoseconds* timeout) {
        std::unique_lock lock(mutex_);
        if (destroyed_) return abi::DARWIN_KERN_TERMINATED;
        if (count_ > 0) {
            --count_;
            return abi::DARWIN_KERN_SUCCESS;
        }
        if (timeout != nullptr && timeout->count() == 0) return abi::DARWIN_KERN_OPERATION_TIMED_OUT;
        ++waiting_;
        const auto woken = [&] { return granted_ > 0 || destroyed_; };
        const std::uint64_t start = graphics::pacing::Now();
        bool timed_out = false;
        if (timeout != nullptr) {
            timed_out = !ready_.wait_for(lock, *timeout, woken);
        } else {
            ready_.wait(lock, woken);
        }
        const std::uint64_t end = graphics::pacing::Now();
        graphics::pacing::Record(graphics::pacing::Wait::kSemaphore, start, end);
        if (timed_out) graphics::pacing::TimedOut(static_cast<std::uint64_t>(timeout->count()), end - start);
        --waiting_;
        if (granted_ > 0) {
            --granted_;
            return abi::DARWIN_KERN_SUCCESS;
        }
        return destroyed_ ? abi::DARWIN_KERN_TERMINATED : abi::DARWIN_KERN_OPERATION_TIMED_OUT;
    }

    void destroy() {
        std::lock_guard lock(mutex_);
        destroyed_ = true;
        ready_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable ready_;
    int count_;
    int waiting_ = 0;
    int granted_ = 0;
    bool destroyed_ = false;
};

struct Entry {
    Port port;
    std::shared_ptr<Semaphore> semaphore;
};

// Names are never reused, so a stale name fails instead of reaching a new object.
class Table {
public:
    Name add(Entry entry) {
        std::unique_lock lock(mutex_);
        if (next_ >= kLastIndex) return 0;
        const Name name = next_++ << 8 | 3;
        entries_.emplace(name, std::move(entry));
        return name;
    }

    std::optional<Entry> find(Name name) {
        std::optional<Entry> entry;
        {
            std::shared_lock lock(mutex_);
            const auto it = entries_.find(name);
            if (it == entries_.end()) return std::nullopt;
            entry = it->second;
        }
        if (!stale(entry->port)) return entry;
        std::unique_lock lock(mutex_);
        forget(name);
        return std::nullopt;
    }

    void remove(Name name) {
        std::unique_lock lock(mutex_);
        entries_.erase(name);
    }

    std::shared_ptr<Semaphore> remove_semaphore(Name name) {
        std::unique_lock lock(mutex_);
        const auto it = entries_.find(name);
        if (it == entries_.end() || it->second.port.kind != Kind::kSemaphore) return nullptr;
        std::shared_ptr<Semaphore> semaphore = std::move(it->second.semaphore);
        entries_.erase(it);
        return semaphore;
    }

    Name thread(pid_t tid) { return keyed(threads_, Kind::kThread, tid, 0); }

    Name other_thread(pid_t tid) {
        const std::uint64_t start = started(tid);
        return start == 0 ? 0 : keyed(threads_, Kind::kThread, tid, start);
    }

    // Each new task, one per crash a handler serves, drops the names of processes and threads that ended.
    Name task(pid_t pid) {
        const std::uint64_t start = started(pid);
        if (start == 0) return 0;
        bool made = false;
        const Name name = keyed(tasks_, Kind::kTask, pid, start, &made);
        if (made) {
            std::unique_lock lock(mutex_);
            std::erase_if(entries_, [this](const auto& entry) {
                if (!stale(entry.second.port)) return false;
                unkey(entry.first);
                return true;
            });
        }
        return name;
    }

    Name find_thread(pid_t tid) const {
        std::shared_lock lock(mutex_);
        const auto it = threads_.find(tid);
        return it == threads_.end() ? 0 : it->second;
    }

    void forget_thread(pid_t tid) {
        std::unique_lock lock(mutex_);
        const auto it = threads_.find(tid);
        if (it == threads_.end()) return;
        entries_.erase(it->second);
        threads_.erase(it);
    }

private:
    // One name per thread or task id and start time, made on first use. Needs mutex_.
    Name current(const std::unordered_map<pid_t, Name>& names, pid_t id, std::uint64_t start) const {
        const auto it = names.find(id);
        if (it == names.end()) return 0;
        const auto entry = entries_.find(it->second);
        return entry != entries_.end() && entry->second.port.start == start ? it->second : 0;
    }

    Name keyed(std::unordered_map<pid_t, Name>& names, Kind kind, pid_t id, std::uint64_t start, bool* made = nullptr) {
        {
            std::shared_lock lock(mutex_);
            if (const Name name = current(names, id, start)) return name;
        }
        std::unique_lock lock(mutex_);
        if (const Name name = current(names, id, start)) return name;
        if (const auto old = names.find(id); old != names.end()) forget(old->second);
        if (next_ >= kLastIndex) return 0;
        const Name name = next_++ << 8 | 3;
        entries_.emplace(name, Entry{{kind, id, start}, nullptr});
        names[id] = name;
        if (made != nullptr) *made = true;
        return name;
    }

    // Need mutex_.
    void unkey(Name name) {
        for (auto* names : {&threads_, &tasks_}) {
            std::erase_if(*names, [name](const auto& entry) { return entry.second == name; });
        }
    }
    void forget(Name name) {
        unkey(name);
        entries_.erase(name);
    }

    static constexpr Name kLastIndex = 1u << 24;
    mutable std::shared_mutex mutex_;
    Name next_ = 0x10;
    std::unordered_map<Name, Entry> entries_;
    std::unordered_map<pid_t, Name> threads_;
    std::unordered_map<pid_t, Name> tasks_;  // other processes' tasks; this one's is kTaskPort
};

// Never destroyed: threads may still call in while the process exits.
Table& table() {
    static Table* value = new Table;
    return *value;
}

// Drops the thread's name when it exits, so a recycled tid gets a new one.
struct ThreadName {
    pid_t tid = 0;
    ~ThreadName() {
        if (tid == 0) return;
        if (const Name name = table().find_thread(tid)) drop_thread_exception_ports(name);
        table().forget_thread(tid);
    }
};
thread_local ThreadName own_name;

Name task_self = kTaskPort;
std::uintptr_t page_size = 0;

std::uintptr_t page() { return static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE)); }

Name darwin_mach_host_self() { return kHostPort; }

Name darwin_mach_thread_self() {
    own_name.tid = gettid();
    return thread_port(own_name.tid);
}

Name darwin_pthread_mach_thread_np(pthread_t thread) {
    if (thread == 0) return 0;
    if (pthread_equal(thread, pthread_self())) return darwin_mach_thread_self();
    const pid_t tid = pthread_gettid_np(thread);
    return tid > 0 ? thread_port(tid) : 0;
}

Return darwin_mach_port_deallocate(Name task, Name name) {
    if (task != kTaskPort) return abi::DARWIN_KERN_INVALID_TASK;
    if (!valid(name)) return abi::DARWIN_KERN_SUCCESS;
    const std::optional<Port> port = find_port(name);
    if (!port) return abi::DARWIN_KERN_INVALID_NAME;
    if (port->kind == Kind::kRight || port->kind == Kind::kPortSet) return deallocate_right(name);
    return abi::DARWIN_KERN_SUCCESS;
}

Return darwin_host_page_size(Name host, std::uintptr_t* out) {
    if (host != kHostPort) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    *out = page();
    return abi::DARWIN_KERN_SUCCESS;
}

Return darwin_host_get_clock_service(Name host, int clock, Name* out) {
    if (host != kHostPort) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (clock == abi::DARWIN_SYSTEM_CLOCK) {
        *out = kSystemClock;
    } else if (clock == abi::DARWIN_CALENDAR_CLOCK) {
        *out = kCalendarClock;
    } else {
        return abi::DARWIN_KERN_INVALID_ARGUMENT;
    }
    return abi::DARWIN_KERN_SUCCESS;
}

// The system clock counts from boot, as mach_absolute_time does.
Return darwin_clock_get_time(Name clock, abi::mach_timespec* out) {
    timespec now{};
    if (clock == kSystemClock) {
        clock_gettime(CLOCK_MONOTONIC_RAW, &now);
    } else if (clock == kCalendarClock) {
        clock_gettime(CLOCK_REALTIME, &now);
    } else {
        return abi::DARWIN_KERN_INVALID_ARGUMENT;
    }
    out->tv_sec = static_cast<std::uint32_t>(now.tv_sec);
    out->tv_nsec = static_cast<std::int32_t>(now.tv_nsec);
    return abi::DARWIN_KERN_SUCCESS;
}

std::shared_ptr<Semaphore> find_semaphore(Name name) {
    const std::optional<Entry> entry = valid(name) ? table().find(name) : std::nullopt;
    return entry ? entry->semaphore : nullptr;
}

Return darwin_semaphore_create(Name task, Name* out, int policy, int value) {
    if (task != kTaskPort || value < 0) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (policy != abi::DARWIN_SYNC_POLICY_FIFO && policy != abi::DARWIN_SYNC_POLICY_FIXED_PRIORITY &&
        policy != abi::DARWIN_SYNC_POLICY_LIFO) {
        return abi::DARWIN_KERN_INVALID_ARGUMENT;
    }
    const Name name = table().add({{Kind::kSemaphore, 0}, std::make_shared<Semaphore>(value)});
    if (name == 0) return abi::DARWIN_KERN_RESOURCE_SHORTAGE;
    *out = name;
    return abi::DARWIN_KERN_SUCCESS;
}

Return darwin_semaphore_destroy(Name task, Name name) {
    if (task != kTaskPort) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    const std::shared_ptr<Semaphore> semaphore = valid(name) ? table().remove_semaphore(name) : nullptr;
    if (!semaphore) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    semaphore->destroy();
    return abi::DARWIN_KERN_SUCCESS;
}

Return darwin_semaphore_signal(Name name) {
    const auto semaphore = find_semaphore(name);
    if (!semaphore) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    semaphore->signal();
    return abi::DARWIN_KERN_SUCCESS;
}

Return darwin_semaphore_signal_all(Name name) {
    const auto semaphore = find_semaphore(name);
    if (!semaphore) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    semaphore->signal_all();
    return abi::DARWIN_KERN_SUCCESS;
}

Return darwin_semaphore_wait(Name name) {
    const auto semaphore = find_semaphore(name);
    return semaphore ? semaphore->wait(nullptr) : abi::DARWIN_KERN_INVALID_ARGUMENT;
}

Return darwin_semaphore_timedwait(Name name, abi::mach_timespec wait) {
    if (wait.tv_nsec < 0 || wait.tv_nsec >= 1'000'000'000) return abi::DARWIN_KERN_INVALID_VALUE;
    const auto semaphore = find_semaphore(name);
    if (!semaphore) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    const std::chrono::nanoseconds timeout = std::chrono::seconds(wait.tv_sec) + std::chrono::nanoseconds(wait.tv_nsec);
    return semaphore->wait(&timeout);
}

Return darwin_vm_allocate(Name task, std::uintptr_t* address, std::uintptr_t size, int flags) {
    if (task != kTaskPort) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    return allocate_pages(address, size, (flags & abi::DARWIN_VM_FLAGS_ANYWHERE) != 0);
}

Return darwin_vm_deallocate(Name task, std::uintptr_t address, std::uintptr_t size) {
    if (task != kTaskPort) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (size == 0) return abi::DARWIN_KERN_SUCCESS;
    const std::uintptr_t mask = page() - 1;
    const std::uintptr_t start = address & ~mask;
    if (address + size < address) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    const std::uintptr_t end = (address + size + mask) & ~mask;
    if (munmap(reinterpret_cast<void*>(start), end - start) != 0) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    return abi::DARWIN_KERN_SUCCESS;
}

const char* darwin_mach_error_string(Return error) {
    switch (error) {
    case abi::DARWIN_KERN_SUCCESS: return "(os/kern) successful";
    case abi::DARWIN_KERN_INVALID_ADDRESS: return "(os/kern) invalid address";
    case abi::DARWIN_KERN_PROTECTION_FAILURE: return "(os/kern) protection failure";
    case abi::DARWIN_KERN_NO_SPACE: return "(os/kern) no space available";
    case abi::DARWIN_KERN_INVALID_ARGUMENT: return "(os/kern) invalid argument";
    case abi::DARWIN_KERN_FAILURE: return "(os/kern) failure";
    case abi::DARWIN_KERN_RESOURCE_SHORTAGE: return "(os/kern) resource shortage";
    case abi::DARWIN_KERN_NOT_RECEIVER: return "(os/kern) not receiver";
    case abi::DARWIN_KERN_NO_ACCESS: return "(os/kern) no access";
    case abi::DARWIN_KERN_ABORTED: return "(os/kern) aborted";
    case abi::DARWIN_KERN_INVALID_NAME: return "(os/kern) invalid name";
    case abi::DARWIN_KERN_INVALID_TASK: return "(os/kern) invalid task";
    case abi::DARWIN_KERN_INVALID_RIGHT: return "(os/kern) invalid right";
    case abi::DARWIN_KERN_INVALID_VALUE: return "(os/kern) invalid value";
    case abi::DARWIN_KERN_TERMINATED: return "(os/kern) terminated";
    case abi::DARWIN_KERN_NOT_SUPPORTED: return "(os/kern) not supported";
    case abi::DARWIN_KERN_NOT_WAITING: return "(os/kern) not waiting";
    case abi::DARWIN_KERN_OPERATION_TIMED_OUT: return "(os/kern) operation timed out";
    case abi::DARWIN_MACH_SEND_INVALID_DEST: return "(ipc/send) invalid destination port";
    default: return "unknown error code";
    }
}

}  // namespace

std::optional<Port> find_port(Name name) {
    switch (name) {
    case kTaskPort: return Port{Kind::kTask, 0};
    case kHostPort: return Port{Kind::kHost, 0};
    case kSystemClock: return Port{Kind::kClock, abi::DARWIN_SYSTEM_CLOCK};
    case kCalendarClock: return Port{Kind::kClock, abi::DARWIN_CALENDAR_CLOCK};
    default: break;
    }
    const std::optional<Entry> entry = valid(name) ? table().find(name) : std::nullopt;
    if (!entry) return std::nullopt;
    return entry->port;
}

Name thread_port(pid_t tid) { return table().thread(tid); }
Name find_thread_port(pid_t tid) { return table().find_thread(tid); }
Name other_thread_port(pid_t tid) { return table().other_thread(tid); }

pid_t thread_owner(pid_t tid) {
    std::ifstream status("/proc/" + std::to_string(tid) + "/status");
    for (std::string line; std::getline(status, line);) {
        if (line.starts_with("Tgid:")) return static_cast<pid_t>(std::strtol(line.c_str() + 5, nullptr, 10));
    }
    return 0;
}
Name task_port(pid_t pid) { return pid == getpid() ? kTaskPort : table().task(pid); }

std::optional<pid_t> task_pid(Name task) {
    if (task == kTaskPort) return getpid();
    const std::optional<Port> port = find_port(task);
    if (!port || port->kind != Kind::kTask) return std::nullopt;
    return port->value;
}
void forget_thread_port(pid_t tid) { table().forget_thread(tid); }

const char* error_string(Return error) { return darwin_mach_error_string(error); }

Name add_name(Kind kind) { return table().add({{kind, 0}, nullptr}); }

void drop_name(Name name) { table().remove(name); }

Return allocate_pages(std::uintptr_t* address, std::size_t size, bool anywhere) {
    if (address == nullptr) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (size == 0) {
        if (anywhere) *address = 0;
        return abi::DARWIN_KERN_SUCCESS;
    }
    const std::uintptr_t mask = page() - 1;
    if (size > SIZE_MAX - mask) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    const std::size_t length = (size + mask) & ~mask;
    void* hint = anywhere ? nullptr : reinterpret_cast<void*>(*address & ~mask);
    const int flags = MAP_PRIVATE | MAP_ANONYMOUS | (anywhere ? 0 : MAP_FIXED_NOREPLACE);
    void* mapped = mmap(hint, length, PROT_READ | PROT_WRITE, flags, -1, 0);
    if (mapped == MAP_FAILED) return abi::DARWIN_KERN_NO_SPACE;
    if (!anywhere && mapped != hint) {
        munmap(mapped, length);
        return abi::DARWIN_KERN_NO_SPACE;
    }
    LabelClientMapping(mapped, length, -1);
    *address = reinterpret_cast<std::uintptr_t>(mapped);
    return abi::DARWIN_KERN_SUCCESS;
}

}  // namespace nightcap::darwin::mach

namespace nightcap::darwin {

void register_mach(loader::HostLibrary& library) {
    using namespace mach;
    page_size = page();
    define(library, "_mach_task_self_", &task_self);
    define(library, "_vm_page_size", &page_size);
    define(library, "_mach_host_self", &darwin_mach_host_self);
    define(library, "_mach_thread_self", &darwin_mach_thread_self);
    define(library, "_pthread_mach_thread_np", &darwin_pthread_mach_thread_np);
    define(library, "_mach_port_deallocate", &darwin_mach_port_deallocate);
    define(library, "_host_page_size", &darwin_host_page_size);
    define(library, "_host_get_clock_service", &darwin_host_get_clock_service);
    define(library, "_clock_get_time", &darwin_clock_get_time);
    define(library, "_semaphore_create", &darwin_semaphore_create);
    define(library, "_semaphore_destroy", &darwin_semaphore_destroy);
    define(library, "_semaphore_signal", &darwin_semaphore_signal);
    define(library, "_semaphore_signal_all", &darwin_semaphore_signal_all);
    define(library, "_semaphore_wait", &darwin_semaphore_wait);
    define(library, "_semaphore_timedwait", &darwin_semaphore_timedwait);
    define(library, "_vm_allocate", &darwin_vm_allocate);
    define(library, "_vm_deallocate", &darwin_vm_deallocate);
    define(library, "_mach_error_string", &darwin_mach_error_string);
}

}  // namespace nightcap::darwin
