// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Mach-O callers of the malloc zone API, and a zone of our own built the way
// libmimalloc builds its: a static malloc_zone_t (version 10) registered by
// pointer. The test checks the routing from the host.

typedef unsigned long size_t;
typedef unsigned long uintptr_t;
typedef int boolean_t;

typedef struct zone zone_t;

typedef struct introspection {
    void* enumerator;
    size_t (*good_size)(zone_t*, size_t);
    boolean_t (*check)(zone_t*);
    void (*print)(zone_t*, boolean_t);
    void (*log)(zone_t*, void*);
    void (*force_lock)(zone_t*);
    void (*force_unlock)(zone_t*);
    void* statistics;
    boolean_t (*zone_locked)(zone_t*);
    void* discharge[4];
    void (*reinit_lock)(zone_t*);
} introspection_t;

struct zone {
    void* reserved1;
    void* reserved2;
    size_t (*size)(zone_t*, const void*);
    void* (*malloc)(zone_t*, size_t);
    void* (*calloc)(zone_t*, size_t, size_t);
    void* (*valloc)(zone_t*, size_t);
    void (*free)(zone_t*, void*);
    void* (*realloc)(zone_t*, void*, size_t);
    void (*destroy)(zone_t*);
    const char* zone_name;
    unsigned (*batch_malloc)(zone_t*, size_t, void**, unsigned);
    void (*batch_free)(zone_t*, void**, unsigned);
    introspection_t* introspect;
    unsigned version;
    void* (*memalign)(zone_t*, size_t, size_t);
    void (*free_definite_size)(zone_t*, void*, size_t);
    size_t (*pressure_relief)(zone_t*, size_t);
    boolean_t (*claimed_address)(zone_t*, void*);
};

zone_t* malloc_create_zone(uintptr_t, unsigned);
zone_t* malloc_default_zone(void);
zone_t* malloc_default_purgeable_zone(void);
void malloc_destroy_zone(zone_t*);
void _malloc_fork_prepare(void);
void _malloc_fork_parent(void);
void _malloc_fork_child(void);
int malloc_get_all_zones(unsigned, void*, uintptr_t**, unsigned*);
const char* malloc_get_zone_name(zone_t*);
void malloc_set_zone_name(zone_t*, const char*);
int malloc_jumpstart(uintptr_t);
void malloc_printf(const char*, ...);
void malloc_zone_batch_free(zone_t*, void**, unsigned);
unsigned malloc_zone_batch_malloc(zone_t*, size_t, void**, unsigned);
void* malloc_zone_calloc(zone_t*, size_t, size_t);
boolean_t malloc_zone_check(zone_t*);
void malloc_zone_free(zone_t*, void*);
zone_t* malloc_zone_from_ptr(const void*);
void malloc_zone_log(zone_t*, void*);
void* malloc_zone_malloc(zone_t*, size_t);
void* malloc_zone_memalign(zone_t*, size_t, size_t);
void malloc_zone_print(zone_t*, boolean_t);
void malloc_zone_print_ptr_info(void*);
void* malloc_zone_realloc(zone_t*, void*, size_t);
void malloc_zone_register(zone_t*);
void malloc_zone_unregister(zone_t*);
void* malloc_zone_valloc(zone_t*, size_t);
void* malloc(size_t);
void free(void*);

// The arena: 64-byte slots, each 16-aligned, with the size in a header.
enum { kSlots = 64, kSlot = 64, kHeader = 16 };
static _Alignas(16) unsigned char arena[kSlots * kSlot];
static size_t used[kSlots];

// Counters the host reads: 0 malloc, 1 free, 2 batch_malloc, 3 batch_free,
// 4 force_lock, 5 force_unlock, 6 reinit_lock, 7 check, 8 print, 9 log,
// 10 size, 11 claimed_address, 12 memalign.
static int counts[16];
int probe_count(int which) { return counts[which]; }
void probe_reset_counts(void) {
    for (int i = 0; i < 16; ++i) counts[i] = 0;
}

static int slot_of(const void* p) {
    const unsigned char* c = p;
    if (c < arena + kHeader || c >= arena + sizeof arena) return -1;
    const size_t offset = (size_t)(c - arena);
    if (offset % kSlot != kHeader) return -1;
    return (int)(offset / kSlot);
}

static void* take(size_t size) {
    if (size > kSlot - kHeader) return 0;
    for (int i = 0; i < kSlots; ++i) {
        if (used[i] == 0) {
            used[i] = size == 0 ? 1 : size;
            return arena + i * kSlot + kHeader;
        }
    }
    return 0;
}

static size_t zone_size(zone_t* z, const void* p) {
    (void)z;
    ++counts[10];
    const int slot = slot_of(p);
    return slot < 0 ? 0 : used[slot];
}
static void* zone_malloc(zone_t* z, size_t size) {
    (void)z;
    ++counts[0];
    return take(size);
}
static void* zone_calloc(zone_t* z, size_t n, size_t size) {
    unsigned char* p = zone_malloc(z, n * size);
    for (size_t i = 0; p != 0 && i < n * size; ++i) p[i] = 0;
    return p;
}
static void* zone_valloc(zone_t* z, size_t size) {
    (void)z;
    (void)size;
    return 0;
}
static void release(void* p) {
    const int slot = slot_of(p);
    if (slot >= 0) used[slot] = 0;
}
static void zone_free(zone_t* z, void* p) {
    (void)z;
    ++counts[1];
    release(p);
}
static void* zone_realloc(zone_t* z, void* p, size_t size) {
    const int slot = slot_of(p);
    if (slot < 0 || size > kSlot - kHeader) return 0;
    used[slot] = size == 0 ? 1 : size;
    (void)z;
    return p;
}
static void zone_destroy(zone_t* z) { (void)z; }
static unsigned zone_batch_malloc(zone_t* z, size_t size, void** results, unsigned n) {
    ++counts[2];
    unsigned done = 0;
    while (done < n && (results[done] = take(size)) != 0) ++done;
    (void)z;
    return done;
}
static void zone_batch_free(zone_t* z, void** pointers, unsigned n) {
    ++counts[3];
    for (unsigned i = 0; i < n; ++i) release(pointers[i]);
    (void)z;
}
static void* zone_memalign(zone_t* z, size_t alignment, size_t size) {
    ++counts[12];
    return alignment <= 16 ? zone_malloc(z, size) : 0;
}
static void zone_free_definite_size(zone_t* z, void* p, size_t size) {
    (void)size;
    zone_free(z, p);
}
static size_t zone_pressure_relief(zone_t* z, size_t goal) {
    (void)z;
    (void)goal;
    return 0;
}
static boolean_t zone_claimed_address(zone_t* z, void* p) {
    (void)z;
    ++counts[11];
    const unsigned char* c = p;
    return c >= arena && c < arena + sizeof arena;
}

static size_t intro_good_size(zone_t* z, size_t size) {
    (void)z;
    return size;
}
static boolean_t intro_check(zone_t* z) {
    (void)z;
    ++counts[7];
    return 1;
}
static void intro_print(zone_t* z, boolean_t verbose) {
    (void)z;
    (void)verbose;
    ++counts[8];
}
static void intro_log(zone_t* z, void* address) {
    (void)z;
    (void)address;
    ++counts[9];
}
static void intro_force_lock(zone_t* z) {
    (void)z;
    ++counts[4];
}
static void intro_force_unlock(zone_t* z) {
    (void)z;
    ++counts[5];
}
static boolean_t intro_zone_locked(zone_t* z) {
    (void)z;
    return 0;
}
static void intro_reinit_lock(zone_t* z) {
    (void)z;
    ++counts[6];
}

static introspection_t custom_introspect = {
    0, intro_good_size,   intro_check,  intro_print,       intro_log, intro_force_lock, intro_force_unlock,
    0, intro_zone_locked, {0, 0, 0, 0}, intro_reinit_lock,
};

static zone_t custom = {
    0,
    0,
    zone_size,
    zone_malloc,
    zone_calloc,
    zone_valloc,
    zone_free,
    zone_realloc,
    zone_destroy,
    "probe",
    zone_batch_malloc,
    zone_batch_free,
    &custom_introspect,
    10,
    zone_memalign,
    zone_free_definite_size,
    zone_pressure_relief,
    zone_claimed_address,
};

// A zone with only the version-0 members.
static zone_t minimal = {
    0,         0, zone_size, zone_malloc, zone_calloc, zone_valloc, zone_free, zone_realloc, zone_destroy,
    "minimal", 0, 0,         0,           0,
};

zone_t* probe_custom_zone(void) { return &custom; }
zone_t* probe_minimal_zone(void) { return &minimal; }

// libmimalloc's start-up: register its zone, then move the default zone
// behind it by unregistering and re-registering it.
void probe_mimalloc_sequence(void) {
    zone_t* purgeable = malloc_default_purgeable_zone();
    malloc_zone_register(&custom);
    zone_t* def = malloc_default_zone();
    if (def != &custom) {
        malloc_zone_unregister(def);
        malloc_zone_register(def);
    }
    malloc_zone_unregister(purgeable);
    malloc_zone_register(purgeable);
}

zone_t* probe_default_zone(void) { return malloc_default_zone(); }
zone_t* probe_purgeable_zone(void) { return malloc_default_purgeable_zone(); }
zone_t* probe_create_zone(void) { return malloc_create_zone(0, 0); }
void probe_destroy_zone(zone_t* z) { malloc_destroy_zone(z); }
void probe_register(zone_t* z) { malloc_zone_register(z); }
void probe_unregister(zone_t* z) { malloc_zone_unregister(z); }
zone_t* probe_from_ptr(const void* p) { return malloc_zone_from_ptr(p); }
void* probe_zone_malloc(zone_t* z, size_t n) { return malloc_zone_malloc(z, n); }
void* probe_zone_calloc(zone_t* z, size_t n, size_t size) { return malloc_zone_calloc(z, n, size); }
void* probe_zone_valloc(zone_t* z, size_t n) { return malloc_zone_valloc(z, n); }
void* probe_zone_realloc(zone_t* z, void* p, size_t n) { return malloc_zone_realloc(z, p, n); }
void* probe_zone_memalign(zone_t* z, size_t a, size_t n) { return malloc_zone_memalign(z, a, n); }
void probe_zone_free(zone_t* z, void* p) { malloc_zone_free(z, p); }
unsigned probe_batch_malloc(zone_t* z, size_t size, void** out, unsigned n) {
    return malloc_zone_batch_malloc(z, size, out, n);
}
void probe_batch_free(zone_t* z, void** p, unsigned n) { malloc_zone_batch_free(z, p, n); }
int probe_all_zones(uintptr_t** out, unsigned* count) { return malloc_get_all_zones(0, 0, out, count); }
const char* probe_get_name(zone_t* z) { return malloc_get_zone_name(z); }
void probe_set_name(zone_t* z, const char* name) { malloc_set_zone_name(z, name); }
boolean_t probe_check(zone_t* z) { return malloc_zone_check(z); }
void probe_print(zone_t* z) { malloc_zone_print(z, 0); }
void probe_log(zone_t* z, void* p) { malloc_zone_log(z, p); }
void probe_print_ptr_info(void* p) { malloc_zone_print_ptr_info(p); }
void probe_fork_prepare(void) { _malloc_fork_prepare(); }
void probe_fork_parent(void) { _malloc_fork_parent(); }
void probe_fork_child(void) { _malloc_fork_child(); }
int probe_jumpstart(void) { return malloc_jumpstart(0); }
void probe_printf(const char* text, int number) { malloc_printf("%s %d\n", text, number); }
void* probe_malloc(size_t n) { return malloc(n); }
void probe_free(void* p) { free(p); }

int main(void) { return 0; }
