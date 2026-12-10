// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Darwin pthread threads, attributes, keys and once. Threads are host
// threads; Darwin's attribute layouts and constants are translated.

#include <asm/prctl.h>
#include <pthread.h>
#include <sched.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <optional>

#include "errno.h"
#include "futex.h"
#include "generated/abi.h"
#include "generated/translate.h"
#include "nightcap/darwin/core_pinning.h"
#include "nightcap/darwin/libsystem.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

// Darwin's per-thread TSD block, which GS points at. Darwin code reads some
// slots inline (libmimalloc reads %gs:0 for its thread id). Slot 0 is the
// thread's pthread_t and slot 1 its errno address, as on Darwin.
constexpr std::size_t kTsdSlots = 768;
thread_local void* tsd[kTsdSlots];

int ret(int host) { return to_darwin_errno(host); }

// <pthread.h> values on Darwin.
constexpr int kCreateJoinable = 1;
constexpr int kCreateDetached = 2;
constexpr int kSchedOther = 1;
constexpr int kSchedRr = 2;
constexpr int kSchedFifo = 4;
constexpr int kInheritSched = 1;
constexpr int kExplicitSched = 2;
constexpr int kCancelAsynchronous = 0x00;
constexpr int kCancelDeferred = 0x02;
constexpr int kCancelDisable = 0x00;
constexpr int kCancelEnable = 0x01;
constexpr int kScopeSystem = 1;
constexpr int kScopeProcess = 2;
// PTHREAD_CANCELED: (void*)1 on Darwin, (void*)-1 on glibc.
void* const kDarwinCanceled = reinterpret_cast<void*>(1);
// Darwin reports one priority range, 15..47, for every policy; 31 is default.
constexpr int kMinPriority = 15;
constexpr int kMaxPriority = 47;
constexpr int kDefaultPriority = 31;

constexpr long kAttrSig = 0x54484441;

// pthread_attr_t is 64 bytes on Darwin: a signature and 56 opaque bytes.
struct Attr {
    long sig;
    int detach;
    int policy;
    int priority;
    int inherit;
    std::size_t stack_size;
};
static_assert(sizeof(Attr) <= 64);

// struct sched_param is {int sched_priority; char opaque[4];} on Darwin.
struct SchedParam {
    int priority;
};

// pthread_once_t is {long sig; char opaque[8];}.
struct Once {
    long sig;
    std::atomic<std::uint32_t> state;
};
static_assert(sizeof(Once) <= 16);

int host_policy(int darwin) {
    switch (darwin) {
    case kSchedOther: return SCHED_OTHER;
    case kSchedRr: return SCHED_RR;
    case kSchedFifo: return SCHED_FIFO;
    default: return -1;
    }
}

int darwin_policy(int host) {
    switch (host) {
    case SCHED_RR: return kSchedRr;
    case SCHED_FIFO: return kSchedFifo;
    default: return kSchedOther;
    }
}

int attr_init(Attr* attr) {
    *attr = Attr{kAttrSig, kCreateJoinable, kSchedOther, kDefaultPriority, kInheritSched, 0};
    return 0;
}

int attr_destroy(Attr* attr) {
    if (attr->sig != kAttrSig) return abi::DARWIN_EINVAL;
    attr->sig = 0;
    return 0;
}

int attr_setdetachstate(Attr* attr, int state) {
    if (attr->sig != kAttrSig || (state != kCreateJoinable && state != kCreateDetached)) return abi::DARWIN_EINVAL;
    attr->detach = state;
    return 0;
}

int attr_getdetachstate(const Attr* attr, int* state) {
    if (attr->sig != kAttrSig) return abi::DARWIN_EINVAL;
    *state = attr->detach;
    return 0;
}

int attr_setstacksize(Attr* attr, std::size_t size) {
    if (attr->sig != kAttrSig || size == 0) return abi::DARWIN_EINVAL;
    attr->stack_size = size;
    return 0;
}

int attr_setschedpolicy(Attr* attr, int policy) {
    if (attr->sig != kAttrSig || host_policy(policy) < 0) return abi::DARWIN_EINVAL;
    attr->policy = policy;
    return 0;
}

// Recorded only: create applies neither policy nor priority on Linux.
int attr_setinheritsched(Attr* attr, int inherit) {
    if (attr->sig != kAttrSig || (inherit != kInheritSched && inherit != kExplicitSched)) return abi::DARWIN_EINVAL;
    attr->inherit = inherit;
    return 0;
}

int attr_setscope(Attr* attr, int scope) {
    if (attr->sig != kAttrSig) return abi::DARWIN_EINVAL;
    if (scope == kScopeSystem) return 0;
    return scope == kScopeProcess ? abi::DARWIN_ENOTSUP : abi::DARWIN_EINVAL;
}

int attr_getschedpolicy(const Attr* attr, int* policy) {
    if (attr->sig != kAttrSig) return abi::DARWIN_EINVAL;
    *policy = attr->policy;
    return 0;
}

int attr_getinheritsched(const Attr* attr, int* inherit) {
    if (attr->sig != kAttrSig) return abi::DARWIN_EINVAL;
    *inherit = attr->inherit;
    return 0;
}

int attr_setschedparam(Attr* attr, const SchedParam* param) {
    if (attr->sig != kAttrSig) return abi::DARWIN_EINVAL;
    attr->priority = param->priority;
    return 0;
}

struct Start {
    void* (*function)(void*);
    void* argument;
    std::optional<cpu_set_t> affinity;
};

void* thread_main(void* raw) {
    const Start start = *static_cast<Start*>(raw);
    delete static_cast<Start*>(raw);
    if (start.affinity) sched_setaffinity(0, sizeof *start.affinity, &*start.affinity);
    attach_thread();
    return start.function(start.argument);
}

// Scheduling attributes are dropped: the host would refuse realtime
// policies to an unprivileged process, failing the whole create.
int create(pthread_t* out, const Attr* attr, void* (*function)(void*), void* argument) {
    if (attr != nullptr && attr->sig != kAttrSig) return abi::DARWIN_EINVAL;
    pthread_attr_t host;
    pthread_attr_init(&host);
    if (attr != nullptr) {
        pthread_attr_setdetachstate(
            &host, attr->detach == kCreateDetached ? PTHREAD_CREATE_DETACHED : PTHREAD_CREATE_JOINABLE);
        if (attr->stack_size != 0) {
            const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
            const std::size_t size = std::max(attr->stack_size, static_cast<std::size_t>(PTHREAD_STACK_MIN));
            pthread_attr_setstacksize(&host, (size + page - 1) / page * page);
        }
    }
    auto* start = new (std::nothrow) Start{function, argument, UnpinnedAffinity()};
    if (start == nullptr) {
        pthread_attr_destroy(&host);
        return abi::DARWIN_EAGAIN;
    }
    const int result = pthread_create(out, &host, thread_main, start);
    pthread_attr_destroy(&host);
    if (result != 0) delete start;
    return ret(result);
}

// Darwin checks a thread before using it: a null one is ESRCH. glibc would follow it.
int join(pthread_t thread, void** value) {
    if (thread == 0) return abi::DARWIN_ESRCH;
    const int result = pthread_join(thread, value);
    if (result == 0 && value != nullptr && *value == PTHREAD_CANCELED) *value = kDarwinCanceled;
    return ret(result);
}

// A canceled thread unwinds its host frames; the unwinder stops at the first Mach-O frame and
// glibc ends the thread from its start routine.
int cancel(pthread_t thread) { return thread == 0 ? abi::DARWIN_ESRCH : ret(pthread_cancel(thread)); }
void testcancel() { pthread_testcancel(); }

int setcancelstate(int state, int* old) {
    if (state != kCancelEnable && state != kCancelDisable) return abi::DARWIN_EINVAL;
    int host_old = 0;
    const int result =
        pthread_setcancelstate(state == kCancelEnable ? PTHREAD_CANCEL_ENABLE : PTHREAD_CANCEL_DISABLE, &host_old);
    if (result == 0 && old != nullptr) *old = host_old == PTHREAD_CANCEL_ENABLE ? kCancelEnable : kCancelDisable;
    return ret(result);
}

int thread_kill(pthread_t thread, int sig) {
    if (thread == 0) return abi::DARWIN_ESRCH;
    const int host = sig == 0 ? 0 : generated::signal_to_host(sig, -1);
    if (host < 0) return abi::DARWIN_EINVAL;
    return ret(pthread_kill(thread, host));
}
int detach(pthread_t thread) { return thread == 0 ? abi::DARWIN_ESRCH : ret(pthread_detach(thread)); }

int threadid_np(pthread_t thread, std::uint64_t* id) {
    if (id == nullptr) return abi::DARWIN_EINVAL;
    const pid_t tid = thread == 0 ? gettid() : pthread_gettid_np(thread);
    if (tid <= 0) return abi::DARWIN_ESRCH;
    *id = static_cast<std::uint64_t>(tid);
    return 0;
}

int stack_attr(pthread_t thread, void** low, std::size_t* size) {
    pthread_attr_t attr;
    if (pthread_getattr_np(thread, &attr) != 0) return -1;
    pthread_attr_getstack(&attr, low, size);
    pthread_attr_destroy(&attr);
    return 0;
}

// Darwin returns the top of the stack, its highest address.
// For a null thread both stack queries return ESRCH itself, as Darwin does.
void* get_stackaddr_np(pthread_t thread) {
    if (thread == 0) return reinterpret_cast<void*>(abi::DARWIN_ESRCH);
    void* low = nullptr;
    std::size_t size = 0;
    if (stack_attr(thread, &low, &size) != 0) return nullptr;
    return static_cast<char*>(low) + size;
}

std::size_t get_stacksize_np(pthread_t thread) {
    if (thread == 0) return abi::DARWIN_ESRCH;
    void* low = nullptr;
    std::size_t size = 0;
    return stack_attr(thread, &low, &size) == 0 ? size : 0;
}

// Darwin names only the calling thread; Linux caps names at 15 bytes.
// A null name clears it, as on Darwin.
int setname_np(const char* name) {
    char truncated[16] = {};
    if (name != nullptr) std::strncpy(truncated, name, sizeof truncated - 1);
    return ret(pthread_setname_np(pthread_self(), truncated));
}

constexpr unsigned kQosUserInteractive = 0x21;
constexpr unsigned kQosUserInitiated = 0x19;
constexpr unsigned kQosDefault = 0x15;
constexpr unsigned kQosBackground = 0x09;

thread_local unsigned t_qos = 0;

const char* qos_name(unsigned qos) {
    switch (qos) {
    case kQosUserInteractive: return "user-interactive";
    case kQosUserInitiated: return "user-initiated";
    case kQosDefault: return "default";
    case 0x11: return "utility";
    case kQosBackground: return "background";
    default: return "unspecified";
    }
}

int set_qos_class_self_np(unsigned qos, int) {
    const bool changed = t_qos != qos;
    t_qos = qos;
    const char* where = PinForQos(qos);
    static std::atomic<int> logged{0};
    if (changed && logged.fetch_add(1, std::memory_order_relaxed) < 64) {
        char name[16] = "?";
        pthread_getname_np(pthread_self(), name, sizeof name);
        std::fprintf(stderr, "[qos] %s asked for %s: %s\n", name, qos_name(qos), where);
    }
    return 0;
}

unsigned qos_class_self_np() {
    if (t_qos != 0) return t_qos;
    return gettid() == getpid() ? kQosUserInteractive : kQosDefault;
}

int cpu_number_np(std::size_t* out) {
    if (out == nullptr) return abi::DARWIN_EINVAL;
    const int cpu = sched_getcpu();
    *out = cpu < 0 ? 0 : static_cast<std::size_t>(cpu);
    return 0;
}

int getschedparam(pthread_t thread, int* policy, SchedParam* param) {
    if (thread == 0) return abi::DARWIN_ESRCH;
    int host_policy_value = 0;
    sched_param host{};
    if (const int result = pthread_getschedparam(thread, &host_policy_value, &host); result != 0) {
        return ret(result);
    }
    *policy = darwin_policy(host_policy_value);
    param->priority = kDefaultPriority;
    if (host_policy_value == SCHED_RR || host_policy_value == SCHED_FIFO) {
        // Inverts setschedparam's mapping; rounding up recovers the Darwin value.
        const int low = sched_get_priority_min(host_policy_value);
        const int high = sched_get_priority_max(host_policy_value);
        if (high > low) {
            const int span = (std::max(host.sched_priority, low) - low) * (kMaxPriority - kMinPriority);
            param->priority = kMinPriority + (span + (high - low) - 1) / (high - low);
        }
    }
    return 0;
}

int setschedparam(pthread_t thread, int policy, const SchedParam* param) {
    const int host = host_policy(policy);
    if (host < 0) return abi::DARWIN_EINVAL;
    if (host == SCHED_OTHER) return 0;
    const int low = sched_get_priority_min(host);
    const int high = sched_get_priority_max(host);
    const int clamped = std::clamp(param->priority, kMinPriority, kMaxPriority);
    const sched_param mapped{low + (clamped - kMinPriority) * (high - low) / (kMaxPriority - kMinPriority)};
    return ret(pthread_setschedparam(thread, host, &mapped));
}

int priority_max(int policy) { return host_policy(policy) < 0 ? -1 : kMaxPriority; }
int priority_min(int policy) { return host_policy(policy) < 0 ? -1 : kMinPriority; }

int setcanceltype(int type, int* old) {
    int host_old = 0;
    const int host = type == kCancelAsynchronous ? PTHREAD_CANCEL_ASYNCHRONOUS : PTHREAD_CANCEL_DEFERRED;
    if (type != kCancelAsynchronous && type != kCancelDeferred) return abi::DARWIN_EINVAL;
    const int result = pthread_setcanceltype(host, &host_old);
    if (result == 0 && old != nullptr) {
        *old = host_old == PTHREAD_CANCEL_ASYNCHRONOUS ? kCancelAsynchronous : kCancelDeferred;
    }
    return ret(result);
}

// Darwin keys are 8 bytes, host keys 4: writing *key directly would leave
// the caller's high half uninitialized.
int key_create(unsigned long* key, void (*destructor)(void*)) {
    pthread_key_t host = 0;
    const int result = pthread_key_create(&host, destructor);
    if (result == 0) *key = host;
    return ret(result);
}

int key_delete(unsigned long key) { return ret(pthread_key_delete(static_cast<pthread_key_t>(key))); }
void* getspecific(unsigned long key) { return pthread_getspecific(static_cast<pthread_key_t>(key)); }
int setspecific(unsigned long key, const void* value) {
    return ret(pthread_setspecific(static_cast<pthread_key_t>(key), value));
}

constexpr std::uint32_t kOnceIdle = 0;
constexpr std::uint32_t kOnceRunning = 1;
constexpr std::uint32_t kOnceDone = 2;
constexpr std::uint32_t kOnceWaited = 3;

int once(Once* control, void (*function)()) {
    std::uint32_t state = control->state.load(std::memory_order_acquire);
    if (state == kOnceDone) return 0;
    if (state == kOnceIdle && control->state.compare_exchange_strong(state, kOnceRunning, std::memory_order_acquire)) {
        function();
        if (control->state.exchange(kOnceDone, std::memory_order_release) == kOnceWaited) {
            futex_wake_all(&control->state);
        }
        return 0;
    }
    while (state != kOnceDone) {
        if (state == kOnceRunning) {
            control->state.compare_exchange_strong(state, kOnceWaited, std::memory_order_acquire);
            if (state == kOnceDone) break;
        }
        futex_wait(&control->state, kOnceWaited, nullptr, graphics::pacing::Wait::kOnce);
        state = control->state.load(std::memory_order_acquire);
    }
    return 0;
}

int atfork(void (*prepare)(), void (*parent)(), void (*child)()) { return ret(pthread_atfork(prepare, parent, child)); }

}  // namespace

// Async-signal-safe: the signal trampoline calls it on every delivery.
void attach_thread() {
    if (tsd[0] == reinterpret_cast<void*>(pthread_self())) return;
    tsd[0] = reinterpret_cast<void*>(pthread_self());
    tsd[1] = darwin_errno_location();
    if (syscall(SYS_arch_prctl, ARCH_SET_GS, &tsd[0]) != 0) {
        std::perror("nightcap: arch_prctl(ARCH_SET_GS)");
        std::abort();
    }
}

void register_thread(loader::HostLibrary& library) {
    define(library, "_pthread_attr_init", &attr_init);
    define(library, "_pthread_attr_destroy", &attr_destroy);
    define(library, "_pthread_attr_setdetachstate", &attr_setdetachstate);
    define(library, "_pthread_attr_getdetachstate", &attr_getdetachstate);
    define(library, "_pthread_attr_setstacksize", &attr_setstacksize);
    define(library, "_pthread_attr_setschedpolicy", &attr_setschedpolicy);
    define(library, "_pthread_attr_setschedparam", &attr_setschedparam);
    define(library, "_pthread_attr_setinheritsched", &attr_setinheritsched);
    define(library, "_pthread_attr_getinheritsched", &attr_getinheritsched);
    define(library, "_pthread_attr_setscope", &attr_setscope);
    define(library, "_pthread_attr_getschedpolicy", &attr_getschedpolicy);
    define(library, "_pthread_cancel", &cancel);
    define(library, "_pthread_testcancel", &testcancel);
    define(library, "_pthread_setcancelstate", &setcancelstate);
    define(library, "_pthread_kill", &thread_kill);
    define(library, "_pthread_create", &create);
    define(library, "_pthread_join", &join);
    define(library, "_pthread_detach", &detach);
    define(library, "_pthread_exit", &::pthread_exit);
    define(library, "_pthread_self", &::pthread_self);
    define(library, "_pthread_equal", &::pthread_equal);
    define(library, "_pthread_threadid_np", &threadid_np);
    define(library, "_pthread_get_stackaddr_np", &get_stackaddr_np);
    define(library, "_pthread_get_stacksize_np", &get_stacksize_np);
    define(library, "_pthread_setname_np", &setname_np);
    define(library, "_pthread_set_qos_class_self_np", &set_qos_class_self_np);
    define(library, "_qos_class_self_np", &qos_class_self_np);
    define(library, "_pthread_cpu_number_np", &cpu_number_np);
    define(library, "_pthread_getschedparam", &getschedparam);
    define(library, "_pthread_setschedparam", &setschedparam);
    define(library, "_pthread_setcanceltype", &setcanceltype);
    define(library, "_pthread_key_create", &key_create);
    define(library, "_pthread_key_delete", &key_delete);
    define(library, "_pthread_getspecific", &getspecific);
    define(library, "_pthread_setspecific", &setspecific);
    define(library, "_pthread_once", &once);
    define(library, "_pthread_atfork", &atfork);
    define(library, "_sched_yield", &::sched_yield);
    define(library, "_sched_get_priority_max", &priority_max);
    define(library, "_sched_get_priority_min", &priority_min);
}

}  // namespace nightcap::darwin
