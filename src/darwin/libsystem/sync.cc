// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Darwin mutexes, condition variables, rwlocks and __ulock. Darwin's static
// initializers are a signature followed by zeroes, so every object must work
// from that state with no init call.

#include <pthread.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <ctime>
#include <new>

#include "errno.h"
#include "futex.h"
#include "generated/abi.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

int ret(int host) { return to_darwin_errno(host); }

constexpr int kEinval = abi::DARWIN_EINVAL;
constexpr int kEbusy = abi::DARWIN_EBUSY;
constexpr int kEdeadlk = abi::DARWIN_EDEADLK;
constexpr int kEperm = abi::DARWIN_EPERM;
constexpr int kEtimedout = abi::DARWIN_ETIMEDOUT;

std::uint32_t current_tid() {
    thread_local const auto tid = static_cast<std::uint32_t>(gettid());
    return tid;
}

// Darwin's mutex types (Linux numbers recursive and errorcheck the other way).
constexpr int kMutexNormal = 0;
constexpr int kMutexErrorCheck = 1;
constexpr int kMutexRecursive = 2;

constexpr long kMutexSig = 0x4d555458;
constexpr long kMutexSigInit = 0x32aaaba7;
constexpr long kMutexSigInitErrorCheck = 0x32aaaba1;
constexpr long kMutexSigInitRecursive = 0x32aaaba2;
constexpr long kMutexSigInitFirstFit = 0x32aaaba3;
constexpr long kMutexAttrSig = 0x4d545841;

// pthread_mutex_t is 64 bytes on Darwin: a signature and 56 opaque bytes.
struct Mutex {
    long sig;
    // 0 unlocked, 1 locked, 2 locked with waiters.
    std::atomic<std::uint32_t> state;
    std::atomic<std::uint32_t> owner;
    std::uint32_t count;
    // A Darwin type plus one; 0 means the type comes from the signature.
    std::uint32_t type;
};
static_assert(sizeof(Mutex) <= 64);

struct MutexAttr {
    long sig;
    int type;
    int policy;
};
static_assert(sizeof(MutexAttr) <= 16);

int mutex_type(const Mutex* mutex) {
    if (mutex->type != 0) return static_cast<int>(mutex->type) - 1;
    switch (mutex->sig) {
    case kMutexSigInitErrorCheck: return kMutexErrorCheck;
    case kMutexSigInitRecursive: return kMutexRecursive;
    case kMutexSigInit:
    case kMutexSigInitFirstFit: return kMutexNormal;
    default: return -1;
    }
}

void acquire(Mutex* mutex) {
    std::uint32_t c = 0;
    if (mutex->state.compare_exchange_strong(c, 1, std::memory_order_acquire)) return;
    for (int spin = 0; spin < 100 && c == 1; ++spin) {
        __builtin_ia32_pause();
        c = 0;
        if (mutex->state.compare_exchange_weak(c, 1, std::memory_order_acquire)) return;
    }
    if (c != 2) c = mutex->state.exchange(2, std::memory_order_acquire);
    while (c != 0) {
        futex_wait(&mutex->state, 2, nullptr, graphics::pacing::Wait::kMutex);
        c = mutex->state.exchange(2, std::memory_order_acquire);
    }
}

void release(Mutex* mutex) {
    if (mutex->state.fetch_sub(1, std::memory_order_release) != 1) {
        mutex->state.store(0, std::memory_order_release);
        futex_wake(&mutex->state, 1);
    }
}

int mutex_attr_init(MutexAttr* attr) {
    *attr = MutexAttr{kMutexAttrSig, kMutexNormal, 0};
    return 0;
}

int mutex_attr_destroy(MutexAttr* attr) {
    if (attr->sig != kMutexAttrSig) return kEinval;
    attr->sig = 0;
    return 0;
}

int mutex_attr_settype(MutexAttr* attr, int type) {
    if (attr->sig != kMutexAttrSig || type < kMutexNormal || type > kMutexRecursive) return kEinval;
    attr->type = type;
    return 0;
}

// PTHREAD_PRIO_NONE, _INHERIT or _PROTECT. Accepted and not kept: the futex mutex has no priorities.
int mutex_attr_setprotocol(MutexAttr* attr, int protocol) {
    if (attr->sig != kMutexAttrSig || protocol < 0 || protocol > 2) return kEinval;
    return 0;
}

// Fairshare (1) and first-fit (3) both map to the same futex mutex.
int mutex_attr_setpolicy_np(MutexAttr* attr, int policy) {
    if (attr->sig != kMutexAttrSig || (policy != 1 && policy != 3)) return kEinval;
    attr->policy = policy;
    return 0;
}

int mutex_init(Mutex* mutex, const MutexAttr* attr) {
    if (attr != nullptr && attr->sig != kMutexAttrSig) return kEinval;
    const int type = attr != nullptr ? attr->type : kMutexNormal;
    mutex->state.store(0, std::memory_order_relaxed);
    mutex->owner.store(0, std::memory_order_relaxed);
    mutex->count = 0;
    mutex->type = static_cast<std::uint32_t>(type + 1);
    mutex->sig = kMutexSig;
    return 0;
}

int mutex_destroy(Mutex* mutex) {
    if (mutex_type(mutex) < 0) return kEinval;
    if (mutex->state.load(std::memory_order_relaxed) != 0) return kEbusy;
    mutex->sig = 0;
    return 0;
}

int mutex_lock(Mutex* mutex) {
    const int type = mutex_type(mutex);
    if (type < 0) return kEinval;
    if (type != kMutexNormal && mutex->owner.load(std::memory_order_relaxed) == current_tid()) {
        if (type == kMutexErrorCheck) return kEdeadlk;
        ++mutex->count;
        return 0;
    }
    acquire(mutex);
    mutex->owner.store(current_tid(), std::memory_order_relaxed);
    mutex->count = 1;
    return 0;
}

int mutex_trylock(Mutex* mutex) {
    const int type = mutex_type(mutex);
    if (type < 0) return kEinval;
    if (type == kMutexRecursive && mutex->owner.load(std::memory_order_relaxed) == current_tid()) {
        ++mutex->count;
        return 0;
    }
    std::uint32_t expected = 0;
    if (!mutex->state.compare_exchange_strong(expected, 1, std::memory_order_acquire)) return kEbusy;
    mutex->owner.store(current_tid(), std::memory_order_relaxed);
    mutex->count = 1;
    return 0;
}

int mutex_unlock(Mutex* mutex) {
    const int type = mutex_type(mutex);
    if (type < 0) return kEinval;
    if (type != kMutexNormal) {
        if (mutex->owner.load(std::memory_order_relaxed) != current_tid()) return kEperm;
        if (--mutex->count != 0) return 0;
    }
    mutex->owner.store(0, std::memory_order_relaxed);
    release(mutex);
    return 0;
}

constexpr long kCondSig = 0x434f4e44;
constexpr long kCondSigInit = 0x3cb0b1bb;
constexpr long kCondAttrSig = 0x434e4441;

// pthread_cond_t is {long sig; char opaque[40];}. A waiter sleeps until
// sequence moves; waiters lets signal skip the syscall when nobody waits.
struct Cond {
    long sig;
    std::atomic<std::uint32_t> sequence;
    std::atomic<std::uint32_t> waiters;
};
static_assert(sizeof(Cond) <= 48);

struct CondAttr {
    long sig;
};

bool valid(const Cond* cond) { return cond->sig == kCondSig || cond->sig == kCondSigInit; }

int cond_attr_init(CondAttr* attr) {
    attr->sig = kCondAttrSig;
    return 0;
}

int cond_attr_destroy(CondAttr* attr) {
    attr->sig = 0;
    return 0;
}

int cond_init(Cond* cond, const CondAttr*) {
    cond->sequence.store(0, std::memory_order_relaxed);
    cond->waiters.store(0, std::memory_order_relaxed);
    cond->sig = kCondSig;
    return 0;
}

int cond_destroy(Cond* cond) {
    if (!valid(cond)) return kEinval;
    if (cond->waiters.load() != 0) return kEbusy;
    cond->sig = 0;
    return 0;
}

enum class Deadline { kNone, kAbsoluteRealtime, kRelative };

// A recursive mutex held more than once loses one level and stays held while
// waiting, as in Darwin's libpthread. Keep it: releasing fully would diverge.
int cond_wait_impl(Cond* cond, Mutex* mutex, const timespec* time, Deadline kind) {
    if (!valid(cond) || mutex_type(mutex) < 0) return kEinval;
    if (time != nullptr && (time->tv_nsec < 0 || time->tv_nsec >= 1'000'000'000)) return kEinval;
    cond->waiters.fetch_add(1);
    const std::uint32_t sequence = cond->sequence.load();
    if (const int unlocked = mutex_unlock(mutex); unlocked != 0) {
        cond->waiters.fetch_sub(1);
        return unlocked;
    }
    int result = 0;
    switch (kind) {
    case Deadline::kNone: result = futex_wait(&cond->sequence, sequence, nullptr, graphics::pacing::Wait::kCond); break;
    case Deadline::kAbsoluteRealtime:
        result = futex_wait_until_realtime(&cond->sequence, sequence, time, graphics::pacing::Wait::kCond);
        break;
    case Deadline::kRelative:
        result = futex_wait(&cond->sequence, sequence, time, graphics::pacing::Wait::kCond);
        break;
    }
    cond->waiters.fetch_sub(1);
    mutex_lock(mutex);
    return result == ETIMEDOUT ? kEtimedout : 0;
}

int cond_wait(Cond* cond, Mutex* mutex) { return cond_wait_impl(cond, mutex, nullptr, Deadline::kNone); }

int cond_timedwait(Cond* cond, Mutex* mutex, const timespec* deadline) {
    return cond_wait_impl(cond, mutex, deadline, Deadline::kAbsoluteRealtime);
}

int cond_timedwait_relative_np(Cond* cond, Mutex* mutex, const timespec* timeout) {
    return cond_wait_impl(cond, mutex, timeout, Deadline::kRelative);
}

int cond_signal(Cond* cond) {
    if (!valid(cond)) return kEinval;
    cond->sequence.fetch_add(1);
    if (cond->waiters.load() != 0) futex_wake(&cond->sequence, 1);
    return 0;
}

int cond_broadcast(Cond* cond) {
    if (!valid(cond)) return kEinval;
    cond->sequence.fetch_add(1);
    if (cond->waiters.load() != 0) futex_wake_all(&cond->sequence);
    return 0;
}

constexpr long kRwlockSig = 0x52574c4b;
constexpr long kRwlockSigInit = 0x2da8b3b4;

// pthread_rwlock_t is {long sig; char opaque[192];}; the host rwlock lives
// in the opaque bytes. All-zero is glibc's PTHREAD_RWLOCK_INITIALIZER, so
// Darwin's static initializer works unchanged (darwin_test checks this).
struct Rwlock {
    long sig;
    pthread_rwlock_t host;
};
static_assert(sizeof(Rwlock) <= 200);

pthread_rwlock_t* host_rwlock(Rwlock* lock) {
    return lock->sig == kRwlockSig || lock->sig == kRwlockSigInit ? &lock->host : nullptr;
}

int rwlock_init(Rwlock* lock, const void*) {
    new (&lock->host) pthread_rwlock_t;
    if (const int result = pthread_rwlock_init(&lock->host, nullptr); result != 0) return ret(result);
    lock->sig = kRwlockSig;
    return 0;
}

int rwlock_destroy(Rwlock* lock) {
    pthread_rwlock_t* host = host_rwlock(lock);
    if (host == nullptr) return kEinval;
    if (const int result = pthread_rwlock_destroy(host); result != 0) return ret(result);
    lock->sig = 0;
    return 0;
}

template <int (*F)(pthread_rwlock_t*) noexcept>
int rwlock_call(Rwlock* lock) {
    pthread_rwlock_t* host = host_rwlock(lock);
    return host == nullptr ? kEinval : ret(F(host));
}

template <int (*Try)(pthread_rwlock_t*) noexcept, int (*Lock)(pthread_rwlock_t*) noexcept>
int rwlock_lock(Rwlock* lock) {
    pthread_rwlock_t* host = host_rwlock(lock);
    if (host == nullptr) return kEinval;
    if (Try(host) == 0) return 0;
    const graphics::pacing::Timed timed(graphics::pacing::Wait::kRwlock);
    return ret(Lock(host));
}

int timed_nanosleep(const timespec* asked, timespec* left) {
    const std::uint64_t start = graphics::pacing::Now();
    errno = 0;
    const int result = ::nanosleep(asked, left);
    if (result != 0) store_host_errno();
    const std::uint64_t end = graphics::pacing::Now();
    graphics::pacing::Record(graphics::pacing::Wait::kSleep, start, end);
    if (result == 0 && asked != nullptr) graphics::pacing::TimedOut(graphics::pacing::ToNs(*asked), end - start);
    return result;
}

int timed_usleep(unsigned int micros) {
    const std::uint64_t start = graphics::pacing::Now();
    errno = 0;
    const int result = ::usleep(micros);
    if (result != 0) store_host_errno();
    const std::uint64_t end = graphics::pacing::Now();
    graphics::pacing::Record(graphics::pacing::Wait::kSleep, start, end);
    if (result == 0) graphics::pacing::TimedOut(std::uint64_t{micros} * 1000, end - start);
    return result;
}

// __ulock_wait/__ulock_wake: Darwin's private futex, used by libc++ atomics.
constexpr std::uint32_t kUlCompareAndWait = 1;
constexpr std::uint32_t kUlUnfairLock = 2;
constexpr std::uint32_t kUlCompareAndWait64 = 5;
constexpr std::uint32_t kUlfWakeAll = 0x100;
constexpr std::uint32_t kUlfWakeThread = 0x200;
constexpr std::uint32_t kUlfNoErrno = 0x01000000;

int ulock_result(std::uint32_t operation, int error) {
    if (error == 0) return 0;
    if (operation & kUlfNoErrno) return -error;
    return darwin_error(error);
}

// A 64-bit wait sleeps on the low word. That misses a wake only if just the
// high word changed in the moment before sleeping; libc++'s counters move
// the low word on every change.
int ulock_wait(std::uint32_t operation, void* address, std::uint64_t value, std::uint32_t timeout_us) {
    const std::uint32_t kind = operation & 0xff;
    if (address == nullptr) return ulock_result(operation, kEinval);
    auto* word = static_cast<std::atomic<std::uint32_t>*>(address);
    if (kind == kUlCompareAndWait64) {
        if (static_cast<std::atomic<std::uint64_t>*>(address)->load() != value) return 0;
    } else if (kind != kUlCompareAndWait && kind != kUlUnfairLock) {
        return ulock_result(operation, abi::DARWIN_ENOTSUP);
    }
    timespec timeout{static_cast<time_t>(timeout_us / 1'000'000), static_cast<long>(timeout_us % 1'000'000) * 1000};
    const int result = futex_wait(word, static_cast<std::uint32_t>(value), timeout_us == 0 ? nullptr : &timeout,
                                  graphics::pacing::Wait::kUlock);
    if (result == ETIMEDOUT) return ulock_result(operation, kEtimedout);
    if (result == EINTR) return ulock_result(operation, abi::DARWIN_EINTR);
    return 0;
}

int ulock_wake(std::uint32_t operation, void* address, std::uint32_t) {
    if (address == nullptr) return ulock_result(operation, kEinval);
    auto* word = static_cast<std::atomic<std::uint32_t>*>(address);
    // A wake aimed at one thread wakes all; the others see a spurious wakeup.
    if (operation & (kUlfWakeAll | kUlfWakeThread)) {
        futex_wake_all(word);
    } else {
        futex_wake(word, 1);
    }
    return 0;
}

}  // namespace

void register_sync(loader::HostLibrary& library) {
    define(library, "_pthread_mutexattr_init", &mutex_attr_init);
    define(library, "_pthread_mutexattr_destroy", &mutex_attr_destroy);
    define(library, "_pthread_mutexattr_settype", &mutex_attr_settype);
    define(library, "_pthread_mutexattr_setprotocol", &mutex_attr_setprotocol);
    define(library, "_pthread_mutexattr_setpolicy_np", &mutex_attr_setpolicy_np);
    define(library, "_pthread_mutex_init", &mutex_init);
    define(library, "_pthread_mutex_destroy", &mutex_destroy);
    define(library, "_pthread_mutex_lock", &mutex_lock);
    define(library, "_pthread_mutex_trylock", &mutex_trylock);
    define(library, "_pthread_mutex_unlock", &mutex_unlock);

    define(library, "_pthread_condattr_init", &cond_attr_init);
    define(library, "_pthread_condattr_destroy", &cond_attr_destroy);
    define(library, "_pthread_cond_init", &cond_init);
    define(library, "_pthread_cond_destroy", &cond_destroy);
    define(library, "_pthread_cond_wait", &cond_wait);
    define(library, "_pthread_cond_timedwait", &cond_timedwait);
    define(library, "_pthread_cond_timedwait_relative_np", &cond_timedwait_relative_np);
    define(library, "_pthread_cond_signal", &cond_signal);
    define(library, "_pthread_cond_broadcast", &cond_broadcast);

    define(library, "_pthread_rwlock_init", &rwlock_init);
    define(library, "_pthread_rwlock_destroy", &rwlock_destroy);
    define(library, "_pthread_rwlock_rdlock", &rwlock_lock<&::pthread_rwlock_tryrdlock, &::pthread_rwlock_rdlock>);
    define(library, "_pthread_rwlock_wrlock", &rwlock_lock<&::pthread_rwlock_trywrlock, &::pthread_rwlock_wrlock>);
    define(library, "_nanosleep", &timed_nanosleep);
    define(library, "_usleep", &timed_usleep);
    define(library, "_pthread_rwlock_tryrdlock", &rwlock_call<&::pthread_rwlock_tryrdlock>);
    define(library, "_pthread_rwlock_trywrlock", &rwlock_call<&::pthread_rwlock_trywrlock>);
    define(library, "_pthread_rwlock_unlock", &rwlock_call<&::pthread_rwlock_unlock>);

    define(library, "___ulock_wait", &ulock_wait);
    define(library, "___ulock_wake", &ulock_wake);
}

}  // namespace nightcap::darwin
