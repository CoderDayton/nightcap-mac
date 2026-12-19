// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Mach task calls on this process's task port and on the task ports other
// processes send, which map to /proc, process_vm_readv and ptrace. Yama
// refuses a tracer that is not an ancestor with EPERM; the holder of a task
// port then asks that process to name it (link::ask_to_trace) and tries again.

#include <pthread.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/ptrace.h>
#include <sys/uio.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "generated/abi.h"
#include "ipc_link.h"
#include "mach.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

using mach::kTaskPort;
using mach::Name;
using mach::Return;

constexpr std::uint32_t kProtRead = 1;
constexpr std::uint32_t kProtWrite = 2;
constexpr std::uint32_t kProtExecute = 4;
constexpr std::uint32_t kInheritShare = 0;
constexpr std::uint32_t kInheritCopy = 1;

unsigned long g_page_mask = static_cast<unsigned long>(sysconf(_SC_PAGESIZE)) - 1;

std::vector<pid_t> threads_of(pid_t pid) {
    std::vector<pid_t> tids;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/proc/" + std::to_string(pid) + "/task", ec)) {
        tids.push_back(static_cast<pid_t>(std::strtol(entry.path().filename().c_str(), nullptr, 10)));
    }
    return tids;
}

Return pid_for_task(Name task, int* pid) {
    const std::optional<pid_t> owner = mach::task_pid(task);
    if (!owner) return abi::DARWIN_KERN_FAILURE;
    *pid = *owner;
    return abi::DARWIN_KERN_SUCCESS;
}

// The scheduler state letter from /proc/<tid>/stat; 0 once the thread is gone. A reaper elsewhere in this
// process may take a stop's wait status, so stops are read here instead.
char state(pid_t tid) {
    std::ifstream stat("/proc/" + std::to_string(tid) + "/stat");
    std::string line;
    std::getline(stat, line);
    const std::size_t end = line.rfind(')');
    return end != std::string::npos && end + 2 < line.size() ? line[end + 2] : 0;
}

bool running(pid_t tid) {
    const char s = state(tid);
    return s == 'R' || s == 'S' || s == 'D';
}

// Another process's threads but its hub: that routes every process's messages, the handler's own included.
std::vector<pid_t> client_threads(pid_t pid) {
    std::vector<pid_t> tids = threads_of(pid);
    std::erase_if(tids, [pid](pid_t tid) {
        std::ifstream comm("/proc/" + std::to_string(pid) + "/task/" + std::to_string(tid) + "/comm");
        std::string name;
        std::getline(comm, name);
        return name == mach::kHubThread;
    });
    return tids;
}

// ptrace answers only the thread that attached, and macOS lets any thread suspend, read and resume a task,
// so every ptrace call runs on this one thread. It also retries releases that cannot happen yet.
class Tracer {
public:
    Tracer() {
        sigset_t all, old;
        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, &old);
        std::thread thread([this] { run(); });
        pthread_sigmask(SIG_SETMASK, &old, nullptr);
        thread.detach();
    }

    template <typename F>
    auto call(F f) -> decltype(f()) {
        std::lock_guard serial(calls_);
        std::optional<decltype(f())> result;
        std::unique_lock lock(mutex_);
        job_ = [&] { result = f(); };
        wake_.notify_all();
        wake_.wait(lock, [this] { return !job_; });
        return *result;
    }

    Return suspend(pid_t pid) {
        Stopped& stopped = stopped_[pid];
        if (stopped.count++ > 0) return abi::DARWIN_KERN_SUCCESS;
        bool asked = false;
        // Threads can start while others stop: pass again until one finds none new.
        for (bool more = true; more;) {
            more = false;
            for (const pid_t tid : client_threads(pid)) {
                if (std::ranges::find(stopped.threads, tid) != stopped.threads.end() || !seize(pid, tid, asked)) {
                    continue;
                }
                stopped.threads.push_back(tid);
                more = true;
            }
        }
        if (stopped.threads.empty()) {
            stopped_.erase(pid);
            return abi::DARWIN_KERN_FAILURE;
        }
        // One still in an uninterruptible wait stops when that ends, before it runs the client's code.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
        while (std::ranges::any_of(stopped.threads, running) && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return abi::DARWIN_KERN_SUCCESS;
    }

    Return resume(pid_t pid) {
        const auto it = stopped_.find(pid);
        if (it == stopped_.end()) return abi::DARWIN_KERN_FAILURE;
        if (--it->second.count > 0) return abi::DARWIN_KERN_SUCCESS;
        for (const pid_t tid : it->second.threads) {
            if (!release(tid)) releasing_.push_back(tid);
        }
        stopped_.erase(it);
        return abi::DARWIN_KERN_SUCCESS;
    }

    bool registers(pid_t tid, abi::darwin_mcontext64& out) const {
        if (std::ranges::none_of(stopped_, [tid](const auto& entry) {
                return std::ranges::find(entry.second.threads, tid) != entry.second.threads.end();
            })) {
            return false;
        }
        user_regs_struct regs{};
        user_fpregs_struct fp{};
        if (ptrace(PTRACE_GETREGS, tid, nullptr, &regs) != 0) return false;
        out.__ss = {regs.rax, regs.rbx, regs.rcx, regs.rdx,    regs.rdi, regs.rsi, regs.rbp,
                    regs.rsp, regs.r8,  regs.r9,  regs.r10,    regs.r11, regs.r12, regs.r13,
                    regs.r14, regs.r15, regs.rip, regs.eflags, regs.cs,  regs.fs,  regs.gs};
        static_assert(sizeof fp == 512);
        if (ptrace(PTRACE_GETFPREGS, tid, nullptr, &fp) == 0) std::memcpy(&out.__fs.__fpu_fcw, &fp, sizeof fp);
        return true;
    }

    // Each stopped thread's fs base. glibc puts a thread's control block there,
    // at the top of the block that holds its stack.
    std::vector<std::uint64_t> thread_bases(pid_t pid) const {
        std::vector<std::uint64_t> bases;
        const auto it = stopped_.find(pid);
        if (it == stopped_.end()) return bases;
        for (const pid_t tid : it->second.threads) {
            user_regs_struct regs{};
            if (ptrace(PTRACE_GETREGS, tid, nullptr, &regs) == 0 && regs.fs_base != 0) bases.push_back(regs.fs_base);
        }
        return bases;
    }

private:
    struct Stopped {
        int count = 0;
        std::vector<pid_t> threads;
    };

    void run() {
        pthread_setname_np(pthread_self(), "nightcap-trace");
        sigset_t faults;
        sigemptyset(&faults);
        for (const int signal : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP}) sigaddset(&faults, signal);
        pthread_sigmask(SIG_UNBLOCK, &faults, nullptr);
        std::unique_lock lock(mutex_);
        for (;;) {
            if (job_) {
                job_();
                job_ = nullptr;
                wake_.notify_all();
            } else if (releasing_.empty()) {
                wake_.wait(lock);
            } else {
                wake_.wait_for(lock, std::chrono::milliseconds(10));
                std::erase_if(releasing_, release);
            }
        }
    }

    // A thread that is seized but will not stop is released once it can be.
    bool seize(pid_t pid, pid_t tid, bool& asked) {
        if (ptrace(PTRACE_SEIZE, tid, nullptr, nullptr) != 0) {
            if (errno != EPERM || std::exchange(asked, true) || !ipc::link::ask_to_trace(pid)) return false;
            if (ptrace(PTRACE_SEIZE, tid, nullptr, nullptr) != 0) return false;
        }
        if (ptrace(PTRACE_INTERRUPT, tid, nullptr, nullptr) == 0) return true;
        releasing_.push_back(tid);
        return false;
    }

    // A thread caught taking a signal gets it back; an interrupt's stop (si_code above 0xff) carries none.
    // Detaching fails until the thread has stopped.
    static bool release(pid_t tid) {
        siginfo_t info{};
        std::uintptr_t signal = 0;
        if (ptrace(PTRACE_GETSIGINFO, tid, nullptr, &info) == 0 && info.si_code <= 0xff) {
            signal = static_cast<std::uintptr_t>(info.si_signo);
        }
        if (ptrace(PTRACE_DETACH, tid, nullptr, reinterpret_cast<void*>(signal)) == 0) return true;
        switch (state(tid)) {
        case 0: return true;
        case 'Z':
        case 'X': return waitpid(tid, nullptr, __WALL | WNOHANG) != 0;
        default: return false;
        }
    }

    std::mutex calls_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::function<void()> job_;
    std::map<pid_t, Stopped> stopped_;
    std::vector<pid_t> releasing_;
};

std::mutex g_tracer_mutex;
Tracer* g_tracer = nullptr;  // a forked child has no tracer thread and traces nothing: it makes its own

Tracer& tracer() {
    static const int registered = pthread_atfork(
        +[] { g_tracer_mutex.lock(); }, +[] { g_tracer_mutex.unlock(); },
        +[] {
            g_tracer = nullptr;
            g_tracer_mutex.unlock();
        });
    (void)registered;
    std::lock_guard lock(g_tracer_mutex);
    if (g_tracer == nullptr) g_tracer = new Tracer;
    return *g_tracer;
}

Return task_suspend(Name task) {
    const std::optional<pid_t> pid = mach::task_pid(task);
    if (!pid) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (*pid == getpid()) return abi::DARWIN_KERN_FAILURE;
    Tracer& t = tracer();
    return t.call([&] { return t.suspend(*pid); });
}

Return task_resume(Name task) {
    const std::optional<pid_t> pid = mach::task_pid(task);
    if (!pid) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    Tracer& t = tracer();
    return t.call([&] { return t.resume(*pid); });
}

Return task_threads(Name task, std::uint32_t** list, std::uint32_t* count) {
    const std::optional<pid_t> pid = mach::task_pid(task);
    if (!pid) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    std::vector<std::uint32_t> names;
    if (*pid == getpid()) {
        for (const pid_t tid : threads_of(*pid)) names.push_back(mach::thread_port(tid));
    } else {
        for (const pid_t tid : client_threads(*pid)) names.push_back(mach::other_thread_port(tid));
    }
    if (names.empty()) return abi::DARWIN_KERN_FAILURE;
    std::uintptr_t address = 0;
    if (const Return error = mach::allocate_pages(&address, names.size() * sizeof(std::uint32_t), true)) return error;
    std::memcpy(reinterpret_cast<void*>(address), names.data(), names.size() * sizeof(std::uint32_t));
    *list = reinterpret_cast<std::uint32_t*>(address);
    *count = static_cast<std::uint32_t>(names.size());
    return abi::DARWIN_KERN_SUCCESS;
}

// The copy is a fresh vm_allocate'd range the caller frees with vm_deallocate.
Return mach_vm_read(Name task, std::uint64_t address, std::uint64_t size, std::uintptr_t* data, std::uint32_t* count) {
    const std::optional<pid_t> pid = mach::task_pid(task);
    if (!pid || size == 0) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    std::uintptr_t copy = 0;
    if (const Return error = mach::allocate_pages(&copy, size, true)) return error;
    iovec local{reinterpret_cast<void*>(copy), size};
    iovec remote{reinterpret_cast<void*>(address), size};
    const auto read = [&] { return process_vm_readv(*pid, &local, 1, &remote, 1, 0) == static_cast<ssize_t>(size); };
    if (!read() && !(errno == EPERM && ipc::link::ask_to_trace(*pid) && read())) {
        munmap(reinterpret_cast<void*>(copy), (size + g_page_mask) & ~g_page_mask);
        return abi::DARWIN_KERN_INVALID_ADDRESS;
    }
    *data = copy;
    *count = static_cast<std::uint32_t>(size);
    return abi::DARWIN_KERN_SUCCESS;
}

// Finds the mapping at or after *address. Only the protection and inheritance
// fields of the submap info are filled; the rest is zero.
Return mach_vm_region_recurse(Name task, std::uint64_t* address, std::uint64_t* size, std::uint32_t* depth,
                              std::uint32_t* info, std::uint32_t* info_count) {
    const std::optional<pid_t> pid = mach::task_pid(task);
    if (!pid) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    std::ifstream maps("/proc/" + std::to_string(*pid) + "/maps");
    std::string line;
    while (std::getline(maps, line)) {
        std::uint64_t start = 0, end = 0, inode = 0;
        char permissions[5] = {};
        int rest = 0;
        if (std::sscanf(line.c_str(), "%lx-%lx %4s %*x %*s %lu %n", &start, &end, permissions, &inode, &rest) != 4 ||
            end <= *address) {
            continue;
        }
        // Linux joins neighbouring unnamed anonymous memory, so one line can hold
        // several thread stacks and heap; a crash handler saves a stack up to its
        // region's end. Split the line at the stopped threads' stack tops.
        if (inode == 0 && line[static_cast<std::size_t>(rest)] == '\0' && *pid != getpid()) {
            const std::uint64_t at = std::max(*address, start);
            Tracer& t = tracer();
            for (const std::uint64_t base : t.call([&] { return t.thread_bases(*pid); })) {
                const std::uint64_t top = (base + g_page_mask) & ~g_page_mask;
                if (top <= start || top >= end) continue;
                if (top <= at)
                    start = top;
                else
                    end = top;
            }
        }
        std::uint32_t protection = 0;
        if (permissions[0] == 'r') protection |= kProtRead;
        if (permissions[1] == 'w') protection |= kProtWrite;
        if (permissions[2] == 'x') protection |= kProtExecute;
        std::memset(info, 0, *info_count * sizeof(std::uint32_t));
        if (*info_count >= 3) {
            info[0] = protection;
            info[1] = protection;
            info[2] = permissions[3] == 's' ? kInheritShare : kInheritCopy;
        }
        *address = start;
        *size = end - start;
        *depth = 0;
        return abi::DARWIN_KERN_SUCCESS;
    }
    return abi::DARWIN_KERN_INVALID_ADDRESS;
}

// No thread sets a precedence, so every thread reports the default importance.
Return thread_policy_get(Name thread, int flavor, int* info, std::uint32_t* count, std::uint32_t* get_default) {
    if (flavor != abi::DARWIN_THREAD_PRECEDENCE_POLICY) return abi::DARWIN_KERN_NOT_SUPPORTED;
    const std::optional<mach::Port> port = mach::find_port(thread);
    if (!port || port->kind != mach::Kind::kThread) return abi::DARWIN_MACH_SEND_INVALID_DEST;
    if (info == nullptr || count == nullptr || *count < abi::DARWIN_THREAD_PRECEDENCE_POLICY_COUNT) {
        return abi::DARWIN_KERN_INVALID_ARGUMENT;
    }
    info[0] = 0;
    *count = abi::DARWIN_THREAD_PRECEDENCE_POLICY_COUNT;
    if (get_default != nullptr) *get_default = 1;
    return abi::DARWIN_KERN_SUCCESS;
}

int proc_get_wakemon_params(int, int*, int*) { return -1; }

}

bool mach::stopped_thread_state(pid_t tid, abi::darwin_mcontext64& out) {
    Tracer& t = tracer();
    return t.call([&] { return t.registers(tid, out); });
}

void register_mach_task(loader::HostLibrary& library) {
    define(library, "_pid_for_task", &pid_for_task);
    define(library, "_task_suspend", &task_suspend);
    define(library, "_task_resume", &task_resume);
    define(library, "_task_threads", &task_threads);
    define(library, "_mach_vm_read", &mach_vm_read);
    define(library, "_mach_vm_region_recurse", &mach_vm_region_recurse);
    define(library, "_thread_policy_get", &thread_policy_get);
    define(library, "_proc_get_wakemon_params", &proc_get_wakemon_params);
    define(library, "_vm_page_mask", &g_page_mask);
}

}
