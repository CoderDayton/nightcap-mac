// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Mach-O program using Darwin pthreads. Types and initializers are written
// out as macOS <pthread.h> defines them, since there is no SDK.

typedef unsigned long size_t;
typedef unsigned long long uint64_t;
typedef struct {
    long sig;
    char opaque[56];
} pthread_mutex_t;
typedef struct {
    long sig;
    char opaque[8];
} pthread_mutexattr_t;
typedef struct {
    long sig;
    char opaque[40];
} pthread_cond_t;
typedef struct {
    long sig;
    char opaque[8];
} pthread_once_t;
typedef struct {
    long sig;
    char opaque[192];
} pthread_rwlock_t;
typedef struct {
    long sig;
    char opaque[56];
} pthread_attr_t;
typedef struct opaque_pthread* pthread_t;
typedef unsigned long pthread_key_t;
struct timespec {
    long tv_sec;
    long tv_nsec;
};

#define PTHREAD_MUTEX_INITIALIZER {0x32AAABA7, {0}}
#define PTHREAD_RECURSIVE_MUTEX_INITIALIZER {0x32AAABA2, {0}}
#define PTHREAD_COND_INITIALIZER {0x3CB0B1BB, {0}}
#define PTHREAD_ONCE_INIT {0x30B1BCBA, {0}}
#define PTHREAD_RWLOCK_INITIALIZER {0x2DA8B3B4, {0}}
#define PTHREAD_MUTEX_ERRORCHECK 1
#define PTHREAD_CREATE_JOINABLE 1
#define PTHREAD_CREATE_DETACHED 2
#define UL_COMPARE_AND_WAIT64 5
#define ULF_WAKE_ALL 0x100

int pthread_mutex_init(pthread_mutex_t*, const pthread_mutexattr_t*);
int pthread_mutex_lock(pthread_mutex_t*);
int pthread_mutex_trylock(pthread_mutex_t*);
int pthread_mutex_unlock(pthread_mutex_t*);
int pthread_mutex_destroy(pthread_mutex_t*);
int pthread_mutexattr_init(pthread_mutexattr_t*);
int pthread_mutexattr_settype(pthread_mutexattr_t*, int);
int pthread_mutexattr_destroy(pthread_mutexattr_t*);
int pthread_cond_wait(pthread_cond_t*, pthread_mutex_t*);
int pthread_cond_signal(pthread_cond_t*);
int pthread_cond_timedwait_relative_np(pthread_cond_t*, pthread_mutex_t*, const struct timespec*);
int pthread_once(pthread_once_t*, void (*)(void));
int pthread_rwlock_rdlock(pthread_rwlock_t*);
int pthread_rwlock_tryrdlock(pthread_rwlock_t*);
int pthread_rwlock_trywrlock(pthread_rwlock_t*);
int pthread_rwlock_unlock(pthread_rwlock_t*);
int pthread_attr_init(pthread_attr_t*);
int pthread_attr_setdetachstate(pthread_attr_t*, int);
int pthread_attr_getdetachstate(const pthread_attr_t*, int*);
int pthread_attr_setstacksize(pthread_attr_t*, size_t);
int pthread_attr_destroy(pthread_attr_t*);
int pthread_attr_setinheritsched(pthread_attr_t*, int);
int pthread_attr_getinheritsched(const pthread_attr_t*, int*);
int pthread_attr_setscope(pthread_attr_t*, int);
int pthread_attr_getschedpolicy(const pthread_attr_t*, int*);
int pthread_setcancelstate(int, int*);
int pthread_cancel(pthread_t);
void pthread_testcancel(void);
int pthread_kill(pthread_t, int);
int pthread_join(pthread_t, void**);
int pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
int pthread_join(pthread_t, void**);
int pthread_detach(pthread_t);
struct sched_param {
    int sched_priority;
    char opaque[4];
};
int pthread_getschedparam(pthread_t, int*, struct sched_param*);
unsigned pthread_mach_thread_np(pthread_t);
size_t pthread_get_stacksize_np(pthread_t);
void* pthread_get_stackaddr_np(pthread_t);
int pthread_cpu_number_np(size_t*);
pthread_t pthread_self(void);
int pthread_key_create(pthread_key_t*, void (*)(void*));
int pthread_setspecific(pthread_key_t, const void*);
void* pthread_getspecific(pthread_key_t);
int pthread_threadid_np(pthread_t, uint64_t*);
int pthread_setname_np(const char*);
int __ulock_wait(unsigned, void*, uint64_t, unsigned);
int __ulock_wake(unsigned, void*, unsigned);

static pthread_mutex_t counter_lock = PTHREAD_MUTEX_INITIALIZER;
static long counter;

static void* count_up(void* rounds) {
    for (long i = 0; i < (long)rounds; ++i) {
        pthread_mutex_lock(&counter_lock);
        ++counter;
        pthread_mutex_unlock(&counter_lock);
    }
    return (void*)rounds;
}

// Four threads add `rounds` each under a statically initialized mutex.
long probe_contended_mutex(long rounds) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_JOINABLE);
    pthread_attr_setstacksize(&attr, 256 * 1024);
    pthread_t threads[4];
    for (int i = 0; i < 4; ++i) {
        if (pthread_create(&threads[i], &attr, count_up, (void*)rounds) != 0) return -1;
    }
    pthread_attr_destroy(&attr);
    long returned = 0;
    for (int i = 0; i < 4; ++i) {
        void* value = 0;
        pthread_join(threads[i], &value);
        returned += (long)value;
    }
    return returned == 4 * rounds ? counter : -2;
}

int probe_mutex_kinds(void) {
    static pthread_mutex_t plain = PTHREAD_MUTEX_INITIALIZER;
    if (pthread_mutex_lock(&plain) != 0 || pthread_mutex_trylock(&plain) != 16) return 1;
    pthread_mutex_unlock(&plain);

    static pthread_mutex_t recursive = PTHREAD_RECURSIVE_MUTEX_INITIALIZER;
    if (pthread_mutex_lock(&recursive) || pthread_mutex_lock(&recursive) || pthread_mutex_trylock(&recursive)) return 2;
    if (pthread_mutex_unlock(&recursive) || pthread_mutex_unlock(&recursive) || pthread_mutex_unlock(&recursive))
        return 3;
    if (pthread_mutex_unlock(&recursive) != 1) return 4;

    pthread_mutexattr_t attr;
    pthread_mutex_t checked;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_ERRORCHECK);
    pthread_mutex_init(&checked, &attr);
    pthread_mutexattr_destroy(&attr);
    if (pthread_mutex_lock(&checked) != 0 || pthread_mutex_lock(&checked) != 11) return 5;
    if (pthread_mutex_destroy(&checked) != 16) return 6;
    pthread_mutex_unlock(&checked);
    if (pthread_mutex_destroy(&checked) != 0) return 7;
    return 0;
}

static pthread_mutex_t ready_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready_cond = PTHREAD_COND_INITIALIZER;
static int ready;

static void* signal_ready(void* unused) {
    pthread_mutex_lock(&ready_lock);
    ready = 1;
    pthread_cond_signal(&ready_cond);
    pthread_mutex_unlock(&ready_lock);
    return unused;
}

int probe_cond(void) {
    struct timespec short_wait = {0, 20 * 1000 * 1000};
    pthread_mutex_lock(&ready_lock);
    if (pthread_cond_timedwait_relative_np(&ready_cond, &ready_lock, &short_wait) != 60) return 1;
    pthread_t thread;
    pthread_create(&thread, 0, signal_ready, 0);
    while (!ready) pthread_cond_wait(&ready_cond, &ready_lock);
    pthread_mutex_unlock(&ready_lock);
    pthread_join(thread, 0);
    return 0;
}

static pthread_once_t once = PTHREAD_ONCE_INIT;
static int once_runs;
static void run_once(void) { ++once_runs; }
static void* call_once(void* unused) {
    pthread_once(&once, run_once);
    return unused;
}

int probe_once(void) {
    pthread_t threads[4];
    for (int i = 0; i < 4; ++i) pthread_create(&threads[i], 0, call_once, 0);
    pthread_once(&once, run_once);
    for (int i = 0; i < 4; ++i) pthread_join(threads[i], 0);
    return once_runs;
}

int probe_rwlock(void) {
    static pthread_rwlock_t lock = PTHREAD_RWLOCK_INITIALIZER;
    if (pthread_rwlock_rdlock(&lock) || pthread_rwlock_tryrdlock(&lock)) return 1;
    if (pthread_rwlock_trywrlock(&lock) != 16) return 2;
    pthread_rwlock_unlock(&lock);
    pthread_rwlock_unlock(&lock);
    if (pthread_rwlock_trywrlock(&lock) != 0) return 3;
    pthread_rwlock_unlock(&lock);
    return 0;
}

static int destructor_runs;
static void count_destructor(void* value) { destructor_runs += value != 0; }
static pthread_key_t key;
static void* set_key(void* unused) {
    pthread_setspecific(key, (void*)1);
    return pthread_getspecific(key);
}

int probe_keys(void) {
    key = ~0ul;
    if (pthread_key_create(&key, count_destructor) != 0 || (key >> 32) != 0) return -1;
    pthread_t thread;
    void* seen = 0;
    pthread_create(&thread, 0, set_key, 0);
    pthread_join(thread, &seen);
    return seen == (void*)1 ? destructor_runs : -2;
}

int probe_detach_state(void) {
    pthread_attr_t attr;
    int state = 0;
    pthread_attr_init(&attr);
    if (pthread_attr_setdetachstate(&attr, 0) != 22) return -1;
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_getdetachstate(&attr, &state);
    return state;
}

// Hundreds: the default (Darwin's PTHREAD_INHERIT_SCHED is 1). Tens: Linux's 0 is refused. Units: explicit (2) kept.
int probe_inherit_sched(void) {
    pthread_attr_t attr;
    int initial = 0, after = 0;
    pthread_attr_init(&attr);
    pthread_attr_getinheritsched(&attr, &initial);
    const int refused = pthread_attr_setinheritsched(&attr, 0) == 22;
    pthread_attr_setinheritsched(&attr, 2);
    pthread_attr_getinheritsched(&attr, &after);
    pthread_attr_destroy(&attr);
    return initial * 100 + refused * 10 + after;
}

// Tens: the state before (Darwin's PTHREAD_CANCEL_ENABLE is 1). Units: a bad state is refused.
int probe_cancel_state(void) {
    int old = -1;
    pthread_setcancelstate(0, &old);
    const int refused = pthread_setcancelstate(5, 0) == 22;
    pthread_setcancelstate(old, 0);
    return old * 10 + refused;
}

static void* spin_until_canceled(void* unused) {
    (void)unused;
    for (;;) pthread_testcancel();
    return 0;
}

// What pthread_join hands back for a canceled thread; Darwin's PTHREAD_CANCELED is 1.
long probe_cancel_join(void) {
    pthread_t thread;
    if (pthread_create(&thread, 0, spin_until_canceled, 0) != 0) return -1;
    if (pthread_cancel(thread) != 0) return -2;
    void* result = 0;
    if (pthread_join(thread, &result) != 0) return -3;
    return (long)result;
}

// Tens: signal 0 probes the thread. Units: a signal Darwin doesn't have is refused.
int probe_thread_kill(void) {
    return (pthread_kill(pthread_self(), 0) == 0) * 10 + (pthread_kill(pthread_self(), 99) == 22);
}

int pthread_mutexattr_setprotocol(pthread_mutexattr_t*, int);

int probe_scope_policy_protocol(void) {
    pthread_attr_t attr;
    pthread_mutexattr_t mutex_attr;
    int policy = 0, bits = 0;
    pthread_attr_init(&attr);
    bits |= (pthread_attr_setscope(&attr, 1) == 0) << 0;
    bits |= (pthread_attr_setscope(&attr, 2) == 45) << 1;
    bits |= (pthread_attr_getschedpolicy(&attr, &policy) == 0 && policy == 1) << 2;
    pthread_attr_destroy(&attr);
    pthread_mutexattr_init(&mutex_attr);
    bits |= (pthread_mutexattr_setprotocol(&mutex_attr, 1) == 0) << 3;
    bits |= (pthread_mutexattr_setprotocol(&mutex_attr, 7) == 22) << 4;
    return bits;
}

static void* gs_matches_self(void* unused) {
    (void)unused;
    void* slot;
    __asm__ volatile("movq %%gs:0, %0" : "=r"(slot));
    return (void*)(long)(slot == (void*)pthread_self());
}

// libmimalloc reads Darwin's TSD slot 0 through %gs.
int probe_gs_self(void) {
    pthread_t thread;
    void* other = 0;
    pthread_create(&thread, 0, gs_matches_self, 0);
    pthread_join(thread, &other);
    return gs_matches_self(0) == (void*)1 && other == (void*)1;
}

int probe_thread_info(void) {
    uint64_t id = 0;
    if (pthread_threadid_np(0, &id) != 0 || id == 0) return 1;
    if (pthread_setname_np("a name longer than linux allows") != 0) return 2;
    // A null name clears it; a null CPU number is refused.
    if (pthread_setname_np(0) != 0) return 3;
    if (pthread_cpu_number_np(0) != 22) return 4;
    return 0;
}

static volatile uint64_t ulock_word;
static void* ulock_waker(void* unused) {
    ulock_word = 0x100000001ull;
    __ulock_wake(UL_COMPARE_AND_WAIT64 | ULF_WAKE_ALL, (void*)&ulock_word, 0);
    return unused;
}

int probe_ulock(void) {
    ulock_word = 0x100000000ull;
    pthread_t thread;
    pthread_create(&thread, 0, ulock_waker, 0);
    while (ulock_word == 0x100000000ull) {
        __ulock_wait(UL_COMPARE_AND_WAIT64, (void*)&ulock_word, 0x100000000ull, 0);
    }
    pthread_join(thread, 0);
    return __ulock_wait(UL_COMPARE_AND_WAIT64, (void*)&ulock_word, 0x100000001ull, 1000) == -1 ? 0 : 1;
}

// A null thread is ESRCH; the stack queries return that number itself, as macOS does.
int probe_null_thread(void) {
    enum { kEsrch = 3 };
    if (pthread_detach(0) != kEsrch) return 1;
    if (pthread_join(0, 0) != kEsrch) return 2;
    int policy = 0;
    struct sched_param param;
    if (pthread_getschedparam(0, &policy, &param) != kEsrch) return 3;
    if (pthread_mach_thread_np(0) != 0) return 4;
    if (pthread_get_stacksize_np(0) != kEsrch) return 5;
    if (pthread_get_stackaddr_np(0) != (void*)kEsrch) return 6;
    return 0;
}

int main(void) { return 0; }
