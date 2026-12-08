// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define EXPORT __attribute__((visibility("default")))
#define ARENA_SIZE (32u * 1024u)
#define HEADER 16u
#define DEFAULT_INTERVAL_MS 10000ul

enum {
    F_MALLOC,
    F_CALLOC,
    F_REALLOC,
    F_REALLOCARRAY,
    F_FREE,
    F_POSIX_MEMALIGN,
    F_ALIGNED_ALLOC,
    F_MEMALIGN,
    F_VALLOC,
    F_PVALLOC,
    F_COUNT
};

static atomic_ullong calls[F_COUNT];
static atomic_ullong alloc_bytes;
static atomic_ullong freed_bytes;
static atomic_llong live_bytes;
static atomic_llong peak_bytes;

static void* (*real_malloc)(size_t);
static void* (*real_calloc)(size_t, size_t);
static void* (*real_realloc)(void*, size_t);
static void (*real_free)(void*);
static int (*real_posix_memalign)(void**, size_t, size_t);
static void* (*real_aligned_alloc)(size_t, size_t);
static void* (*real_memalign)(size_t, size_t);
static void* (*real_valloc)(size_t);
static void* (*real_pvalloc)(size_t);

static atomic_int state;
static _Alignas(16) unsigned char arena[ARENA_SIZE];
static atomic_size_t arena_used;

static unsigned long interval_ms = DEFAULT_INTERVAL_MS;
static int out_fd = STDERR_FILENO;
static unsigned long long last_calls[F_COUNT];
static unsigned long long last_alloc;
static unsigned long long last_freed;

static int in_arena(const void* p) {
    const unsigned char* c = p;
    return c >= arena && c < arena + ARENA_SIZE;
}

static void* arena_alloc(size_t n) {
    if (n > ARENA_SIZE) {
        errno = ENOMEM;
        return NULL;
    }
    size_t need = ((n + 15u) & ~(size_t)15u) + HEADER;
    size_t at = atomic_fetch_add(&arena_used, need);
    if (at + need > ARENA_SIZE) {
        errno = ENOMEM;
        return NULL;
    }
    *(size_t*)(arena + at) = n;
    return arena + at + HEADER;
}

static size_t arena_size(const void* p) { return *(const size_t*)((const unsigned char*)p - HEADER); }

static int resolve(void) {
    int expected = 0;
    if (!atomic_compare_exchange_strong(&state, &expected, 1))
        return atomic_load_explicit(&state, memory_order_acquire) == 2;
    real_malloc = (void* (*)(size_t))dlsym(RTLD_NEXT, "malloc");
    real_calloc = (void* (*)(size_t, size_t))dlsym(RTLD_NEXT, "calloc");
    real_realloc = (void* (*)(void*, size_t))dlsym(RTLD_NEXT, "realloc");
    real_free = (void (*)(void*))dlsym(RTLD_NEXT, "free");
    real_posix_memalign = (int (*)(void**, size_t, size_t))dlsym(RTLD_NEXT, "posix_memalign");
    real_aligned_alloc = (void* (*)(size_t, size_t))dlsym(RTLD_NEXT, "aligned_alloc");
    real_memalign = (void* (*)(size_t, size_t))dlsym(RTLD_NEXT, "memalign");
    real_valloc = (void* (*)(size_t))dlsym(RTLD_NEXT, "valloc");
    real_pvalloc = (void* (*)(size_t))dlsym(RTLD_NEXT, "pvalloc");
    if (!real_malloc || !real_calloc || !real_realloc || !real_free) _exit(127);
    atomic_store_explicit(&state, 2, memory_order_release);
    return 1;
}

static inline int ready(void) { return atomic_load_explicit(&state, memory_order_acquire) == 2 || resolve(); }

static inline void count(int fn) { atomic_fetch_add_explicit(&calls[fn], 1, memory_order_relaxed); }

static void note_alloc(void* p) {
    if (!p) return;
    long long n = (long long)malloc_usable_size(p);
    atomic_fetch_add_explicit(&alloc_bytes, (unsigned long long)n, memory_order_relaxed);
    long long live = atomic_fetch_add_explicit(&live_bytes, n, memory_order_relaxed) + n;
    long long peak = atomic_load_explicit(&peak_bytes, memory_order_relaxed);
    while (live > peak && !atomic_compare_exchange_weak_explicit(&peak_bytes, &peak, live, memory_order_relaxed,
                                                                 memory_order_relaxed)) {
    }
}

static void note_free(size_t n) {
    atomic_fetch_add_explicit(&freed_bytes, n, memory_order_relaxed);
    atomic_fetch_sub_explicit(&live_bytes, (long long)n, memory_order_relaxed);
}

EXPORT void* malloc(size_t n) {
    count(F_MALLOC);
    if (!ready()) return arena_alloc(n);
    void* p = real_malloc(n);
    note_alloc(p);
    return p;
}

EXPORT void* calloc(size_t a, size_t b) {
    count(F_CALLOC);
    if (!ready()) {
        size_t n;
        if (__builtin_mul_overflow(a, b, &n)) {
            errno = ENOMEM;
            return NULL;
        }
        return arena_alloc(n);
    }
    void* p = real_calloc(a, b);
    note_alloc(p);
    return p;
}

static void* realloc_impl(int fn, void* old, size_t n, void* (*call)(void*, size_t)) {
    count(fn);
    if (old && in_arena(old)) {
        void* p = malloc(n);
        if (p) {
            size_t had = arena_size(old);
            memcpy(p, old, had < n ? had : n);
        }
        return p;
    }
    if (!ready()) return arena_alloc(n);
    size_t before = old ? malloc_usable_size(old) : 0;
    void* p = call(old, n);
    if (p) {
        note_alloc(p);
        if (old) note_free(before);
    } else if (old && n == 0) {
        note_free(before);
    }
    return p;
}

static void* call_realloc(void* p, size_t n) { return real_realloc(p, n); }

EXPORT void* realloc(void* old, size_t n) { return realloc_impl(F_REALLOC, old, n, call_realloc); }

EXPORT void* reallocarray(void* old, size_t a, size_t b) {
    size_t n;
    if (__builtin_mul_overflow(a, b, &n)) {
        errno = ENOMEM;
        return NULL;
    }
    return realloc_impl(F_REALLOCARRAY, old, n, call_realloc);
}

EXPORT void free(void* p) {
    count(F_FREE);
    if (!p || in_arena(p)) return;
    if (!ready()) return;
    note_free(malloc_usable_size(p));
    real_free(p);
}

EXPORT int posix_memalign(void** out, size_t align, size_t n) {
    count(F_POSIX_MEMALIGN);
    if (!ready() || !real_posix_memalign) return ENOMEM;
    int rc = real_posix_memalign(out, align, n);
    if (rc == 0) note_alloc(*out);
    return rc;
}

EXPORT void* aligned_alloc(size_t align, size_t n) {
    count(F_ALIGNED_ALLOC);
    if (!ready() || !real_aligned_alloc) {
        errno = ENOMEM;
        return NULL;
    }
    void* p = real_aligned_alloc(align, n);
    note_alloc(p);
    return p;
}

EXPORT void* memalign(size_t align, size_t n) {
    count(F_MEMALIGN);
    if (!ready() || !real_memalign) {
        errno = ENOMEM;
        return NULL;
    }
    void* p = real_memalign(align, n);
    note_alloc(p);
    return p;
}

EXPORT void* valloc(size_t n) {
    count(F_VALLOC);
    if (!ready() || !real_valloc) {
        errno = ENOMEM;
        return NULL;
    }
    void* p = real_valloc(n);
    note_alloc(p);
    return p;
}

EXPORT void* pvalloc(size_t n) {
    count(F_PVALLOC);
    if (!ready() || !real_pvalloc) {
        errno = ENOMEM;
        return NULL;
    }
    void* p = real_pvalloc(n);
    note_alloc(p);
    return p;
}

struct out {
    char buf[512];
    size_t len;
};

static void put_str(struct out* o, const char* s) {
    while (*s && o->len + 1 < sizeof o->buf) o->buf[o->len++] = *s++;
}

static void put_u(struct out* o, unsigned long long v) {
    char tmp[24];
    size_t n = 0;
    do {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n) {
        if (o->len + 1 < sizeof o->buf)
            o->buf[o->len++] = tmp[--n];
        else
            --n;
    }
}

static void put_mib(struct out* o, unsigned long long bytes) {
    unsigned long long mib = 1024ull * 1024ull;
    unsigned long long tenths = (bytes / mib) * 10 + (bytes % mib) * 10 / mib;
    put_u(o, tenths / 10);
    put_str(o, ".");
    put_u(o, tenths % 10);
    put_str(o, " MiB");
}

static void emit(const unsigned long long* c, unsigned long long alloc, unsigned long long freed, const char* label_num,
                 const char* label_unit) {
    unsigned long long aligned = c[F_POSIX_MEMALIGN] + c[F_ALIGNED_ALLOC] + c[F_MEMALIGN] + c[F_VALLOC] + c[F_PVALLOC];
    long long live = atomic_load_explicit(&live_bytes, memory_order_relaxed);
    long long peak = atomic_load_explicit(&peak_bytes, memory_order_relaxed);
    struct out o = {.len = 0};
    put_str(&o, "[heap] pid ");
    put_u(&o, (unsigned long long)getpid());
    put_str(&o, " ");
    put_str(&o, label_num);
    put_str(&o, label_unit);
    put_str(&o, ": ");
    put_u(&o, c[F_MALLOC]);
    put_str(&o, " malloc ");
    put_u(&o, c[F_CALLOC]);
    put_str(&o, " calloc ");
    put_u(&o, c[F_REALLOC] + c[F_REALLOCARRAY]);
    put_str(&o, " realloc ");
    put_u(&o, aligned);
    put_str(&o, " aligned ");
    put_u(&o, c[F_FREE]);
    put_str(&o, " free, +");
    put_mib(&o, alloc);
    put_str(&o, " -");
    put_mib(&o, freed);
    put_str(&o, ", live ");
    put_mib(&o, live > 0 ? (unsigned long long)live : 0);
    put_str(&o, ", peak ");
    put_mib(&o, peak > 0 ? (unsigned long long)peak : 0);
    o.buf[o.len++] = '\n';
    const char* p = o.buf;
    size_t left = o.len;
    while (left) {
        ssize_t w = write(out_fd, p, left);
        if (w < 0) {
            if (errno == EINTR) continue;
            return;
        }
        p += w;
        left -= (size_t)w;
    }
}

static void report_interval(void) {
    unsigned long long now[F_COUNT], delta[F_COUNT];
    for (int i = 0; i < F_COUNT; ++i) {
        now[i] = atomic_load_explicit(&calls[i], memory_order_relaxed);
        delta[i] = now[i] - last_calls[i];
        last_calls[i] = now[i];
    }
    unsigned long long a = atomic_load_explicit(&alloc_bytes, memory_order_relaxed);
    unsigned long long f = atomic_load_explicit(&freed_bytes, memory_order_relaxed);
    unsigned long long da = a - last_alloc, df = f - last_freed;
    last_alloc = a;
    last_freed = f;
    struct out label = {.len = 0};
    if (interval_ms % 1000 == 0) {
        put_u(&label, interval_ms / 1000);
        label.buf[label.len] = 0;
        emit(delta, da, df, label.buf, "s");
    } else {
        put_u(&label, interval_ms);
        label.buf[label.len] = 0;
        emit(delta, da, df, label.buf, "ms");
    }
}

static void report_total(void) {
    unsigned long long now[F_COUNT], sum = 0;
    for (int i = 0; i < F_COUNT; ++i) {
        now[i] = atomic_load_explicit(&calls[i], memory_order_relaxed);
        sum += now[i];
    }
    if (!sum) return;
    emit(now, atomic_load_explicit(&alloc_bytes, memory_order_relaxed),
         atomic_load_explicit(&freed_bytes, memory_order_relaxed), "total", "");
}

static void* reporter(void* arg) {
    (void)arg;
    for (;;) {
        struct timespec ts = {.tv_sec = (time_t)(interval_ms / 1000), .tv_nsec = (long)(interval_ms % 1000) * 1000000L};
        while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
        }
        report_interval();
    }
    return NULL;
}

static void start_reporter(void) {
    if (!interval_ms) return;
    pthread_t t;
    if (pthread_create(&t, NULL, reporter, NULL) == 0) pthread_detach(t);
}

static void after_fork_child(void) {
    for (int i = 0; i < F_COUNT; ++i) {
        atomic_store(&calls[i], 0);
        last_calls[i] = 0;
    }
    atomic_store(&alloc_bytes, 0);
    atomic_store(&freed_bytes, 0);
    atomic_store(&live_bytes, 0);
    atomic_store(&peak_bytes, 0);
    last_alloc = 0;
    last_freed = 0;
    start_reporter();
}

__attribute__((constructor(101))) static void heap_counter_init(void) {
    resolve();
    const char* env = getenv("NIGHTCAP_HEAP_COUNTER_INTERVAL_MS");
    if (env && *env) {
        char* end;
        unsigned long v = strtoul(env, &end, 10);
        if (!*end) interval_ms = v;
    }
    const char* file = getenv("NIGHTCAP_HEAP_COUNTER_FILE");
    if (file && *file) {
        int fd = open(file, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
        if (fd >= 0) out_fd = fd;
    }
    pthread_atfork(NULL, NULL, after_fork_child);
    start_reporter();
}

__attribute__((destructor)) static void heap_counter_fini(void) { report_total(); }
