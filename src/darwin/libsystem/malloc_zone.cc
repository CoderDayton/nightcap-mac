// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Darwin malloc zones. The default zone is the host malloc family, the same
// allocator _malloc and _free forward to, so malloc_default_zone() always
// names it, registered or not. Zones that Mach-O code builds (libmimalloc's)
// are called through their own function pointers; Darwin and SysV x86-64
// share the calling convention. Members past a zone's version are never read.

#include <malloc.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "client_heap.h"
#include "generated/abi.h"
#include "images.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

using boolean_t = int;
using kern_return_t = int;
using vm_address_t = std::uintptr_t;

constexpr kern_return_t kKernSuccess = 0;
constexpr std::size_t kDarwinPage = 4096;
// MALLOC_ABSOLUTE_MAX_SIZE: larger requests fail before reaching the zone.
constexpr std::size_t kMaxSize = SIZE_MAX - 2 * kDarwinPage;
constexpr std::size_t kHostAlignment = 16;
constexpr unsigned kOurVersion = 10;
constexpr unsigned kMemalignVersion = 5;
constexpr unsigned kReinitLockVersion = 9;
constexpr unsigned kClaimedAddressVersion = 10;
constexpr std::size_t kMaxZones = 64;

struct Zone;

// A prefix of malloc_introspection_t: what a version-10 zone may hold.
struct Introspection {
    void* enumerator;
    std::size_t (*good_size)(Zone*, std::size_t);
    boolean_t (*check)(Zone*);
    void (*print)(Zone*, boolean_t);
    void (*log)(Zone*, void*);
    void (*force_lock)(Zone*);
    void (*force_unlock)(Zone*);
    void* statistics;
    boolean_t (*zone_locked)(Zone*);
    void* enable_discharge_checking;
    void* disable_discharge_checking;
    void* discharge;
    void* enumerate_discharged_pointers;
    void (*reinit_lock)(Zone*);
};

// A prefix of malloc_zone_t, through claimed_address (version 10).
struct Zone {
    void* reserved1;
    void* reserved2;
    std::size_t (*size)(Zone*, const void*);
    void* (*malloc)(Zone*, std::size_t);
    void* (*calloc)(Zone*, std::size_t, std::size_t);
    void* (*valloc)(Zone*, std::size_t);
    void (*free)(Zone*, void*);
    void* (*realloc)(Zone*, void*, std::size_t);
    void (*destroy)(Zone*);
    const char* zone_name;
    unsigned (*batch_malloc)(Zone*, std::size_t, void**, unsigned);
    void (*batch_free)(Zone*, void**, unsigned);
    Introspection* introspect;
    unsigned version;
    void* (*memalign)(Zone*, std::size_t, std::size_t);
    void (*free_definite_size)(Zone*, void*, std::size_t);
    std::size_t (*pressure_relief)(Zone*, std::size_t);
    boolean_t (*claimed_address)(Zone*, void*);
};

#define NIGHTCAP_SAME_OFFSET(ours, theirs, member) \
    static_assert(offsetof(ours, member) == offsetof(abi::theirs, member))
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, size);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, malloc);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, calloc);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, valloc);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, free);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, realloc);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, destroy);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, zone_name);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, batch_malloc);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, batch_free);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, introspect);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, version);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, memalign);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, free_definite_size);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, pressure_relief);
NIGHTCAP_SAME_OFFSET(Zone, malloc_zone, claimed_address);
static_assert(sizeof(Zone) == offsetof(abi::malloc_zone, try_free_default));
NIGHTCAP_SAME_OFFSET(Introspection, malloc_introspection, good_size);
NIGHTCAP_SAME_OFFSET(Introspection, malloc_introspection, check);
NIGHTCAP_SAME_OFFSET(Introspection, malloc_introspection, print);
NIGHTCAP_SAME_OFFSET(Introspection, malloc_introspection, log);
NIGHTCAP_SAME_OFFSET(Introspection, malloc_introspection, force_lock);
NIGHTCAP_SAME_OFFSET(Introspection, malloc_introspection, force_unlock);
NIGHTCAP_SAME_OFFSET(Introspection, malloc_introspection, zone_locked);
NIGHTCAP_SAME_OFFSET(Introspection, malloc_introspection, reinit_lock);
#undef NIGHTCAP_SAME_OFFSET

// Darwin's malloc_printf: one line on stderr, prefixed with the program.
// Formats are glibc's; Darwin's %y (a byte count) is not understood.
void vreport(const char* format, va_list args) {
    static const std::string program = [] {
        const std::string path = executable_path();
        const std::size_t slash = path.rfind('/');
        return slash == std::string::npos ? path : path.substr(slash + 1);
    }();
    char line[1024];
    int length = std::snprintf(line, sizeof line, "%s(%d) malloc: ", program.c_str(), static_cast<int>(getpid()));
    if (length < 0) return;
    auto used = static_cast<std::size_t>(length);
    if (used < sizeof line) {
        const int body = std::vsnprintf(line + used, sizeof line - used, format, args);
        if (body > 0) used += static_cast<std::size_t>(body);
    }
    used = std::min(used, sizeof line - 1);
    for (std::size_t written = 0; written < used;) {
        const ssize_t n = ::write(STDERR_FILENO, line + written, used - written);
        if (n <= 0) break;
        written += static_cast<std::size_t>(n);
    }
}

__attribute__((format(printf, 1, 2))) void report(const char* format, ...) {
    va_list args;
    va_start(args, format);
    vreport(format, args);
    va_end(args);
}

void darwin_malloc_printf(const char* format, ...) {
    va_list args;
    va_start(args, format);
    vreport(format, args);
    va_end(args);
}

std::size_t host_size(Zone*, const void* pointer) {
    return pointer == nullptr ? 0 : malloc_usable_size(const_cast<void*>(pointer));
}
void* host_malloc(Zone*, std::size_t size) { return std::malloc(size); }
void* host_calloc(Zone*, std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* host_memalign(Zone*, std::size_t alignment, std::size_t size) {
    void* result = nullptr;
    return posix_memalign(&result, alignment, size) == 0 ? result : nullptr;
}
void* host_valloc(Zone* zone, std::size_t size) { return host_memalign(zone, kDarwinPage, size); }
void host_free(Zone*, void* pointer) { std::free(pointer); }
void host_free_definite_size(Zone*, void* pointer, std::size_t) { std::free(pointer); }
void* host_realloc(Zone*, void* pointer, std::size_t size) { return std::realloc(pointer, size); }
unsigned host_batch_malloc(Zone*, std::size_t size, void** results, unsigned requested) {
    unsigned done = 0;
    while (done < requested && (results[done] = std::malloc(size)) != nullptr) ++done;
    return done;
}
void host_batch_free(Zone*, void** pointers, unsigned count) {
    for (unsigned i = 0; i < count; ++i) std::free(pointers[i]);
}
std::size_t host_pressure_relief(Zone*, std::size_t) {
    malloc_trim(0);
    return 0;
}
// False positives are allowed, and the host can't tell its own pointers.
boolean_t host_claimed_address(Zone*, void* pointer) { return pointer != nullptr; }
void host_destroy_shared(Zone*) {}
void host_destroy_created(Zone* zone);

std::size_t host_good_size(Zone*, std::size_t size) {
    return size <= kHostAlignment ? kHostAlignment : (size + kHostAlignment - 1) & ~(kHostAlignment - 1);
}
boolean_t host_check(Zone*) { return 1; }
void host_print(Zone* zone, boolean_t) {
    const struct mallinfo2 info = mallinfo2();
    report("zone %p (%s): host allocator, %zu bytes in use\n", static_cast<void*>(zone),
           zone->zone_name != nullptr ? zone->zone_name : "", info.uordblks + info.hblkhd);
}
void host_log(Zone*, void*) {}
// glibc's malloc handles fork itself.
void host_lock(Zone*) {}
boolean_t host_locked(Zone*) { return 0; }

Introspection host_introspection = {
    .enumerator = nullptr,
    .good_size = &host_good_size,
    .check = &host_check,
    .print = &host_print,
    .log = &host_log,
    .force_lock = &host_lock,
    .force_unlock = &host_lock,
    .statistics = nullptr,
    .zone_locked = &host_locked,
    .enable_discharge_checking = nullptr,
    .disable_discharge_checking = nullptr,
    .discharge = nullptr,
    .enumerate_discharged_pointers = nullptr,
    .reinit_lock = &host_lock,
};

constexpr Zone host_zone(const char* name, void (*destroy)(Zone*)) {
    return Zone{
        .reserved1 = nullptr,
        .reserved2 = nullptr,
        .size = &host_size,
        .malloc = &host_malloc,
        .calloc = &host_calloc,
        .valloc = &host_valloc,
        .free = &host_free,
        .realloc = &host_realloc,
        .destroy = destroy,
        .zone_name = name,
        .batch_malloc = &host_batch_malloc,
        .batch_free = &host_batch_free,
        .introspect = &host_introspection,
        .version = kOurVersion,
        .memalign = &host_memalign,
        .free_definite_size = &host_free_definite_size,
        .pressure_relief = &host_pressure_relief,
        .claimed_address = &host_claimed_address,
    };
}

Zone default_zone = host_zone("DefaultMallocZone", &host_destroy_shared);
Zone purgeable_zone = host_zone("DefaultPurgeableMallocZone", &host_destroy_shared);

// The registry, in registration order like Darwin's malloc_zones. The array
// is never moved: malloc_get_all_zones hands it out.
std::mutex registry_lock;
Zone* zones[kMaxZones] = {&default_zone};
unsigned zone_count = 1;

// Guarded by registry_lock; never destroyed, as Mach-O code may use zones
// during exit.
struct Books {
    std::set<const char*> owned_names;  // allocated by malloc_set_zone_name
    // Created zones are recycled, never freed, so a lookup racing a destroy
    // never touches freed memory.
    std::set<const Zone*> created;
    std::vector<Zone*> retired;
};

Books& books() {
    static Books* const instance = new Books;
    return *instance;
}

bool is_host_zone(const Zone* zone) {
    return zone == &default_zone || zone == &purgeable_zone || books().created.contains(zone);
}

void host_destroy_created(Zone* zone) {
    const std::lock_guard guard(registry_lock);
    std::vector<Zone*>& retired = books().retired;
    if (std::find(retired.begin(), retired.end(), zone) == retired.end()) retired.push_back(zone);
}

struct Snapshot {
    Zone* zones[kMaxZones];
    bool host[kMaxZones];
    unsigned count;
};

// The registered zones that are not ours, for frees of pointers mimalloc doesn't own. It is
// rebuilt under registry_lock on each registration change and read without a lock; replaced
// copies are kept, as a free may still be reading one (registrations are few).
struct ClientZones {
    Zone* zones[kMaxZones];
    unsigned count;
};
std::atomic<const ClientZones*> published_clients{nullptr};

void publish_client_zones() {
    auto* next = new ClientZones{};
    for (unsigned i = 0; i < zone_count; ++i) {
        if (!is_host_zone(zones[i])) next->zones[next->count++] = zones[i];
    }
    published_clients.store(next->count == 0 ? nullptr : next, std::memory_order_release);
    if (next->count == 0) delete next;
}

// Zone code runs outside the lock: it may register zones itself.
Snapshot snapshot() {
    Snapshot out{};
    const std::lock_guard guard(registry_lock);
    for (unsigned i = 0; i < zone_count; ++i) {
        out.zones[i] = zones[i];
        out.host[i] = is_host_zone(zones[i]);
    }
    out.count = zone_count;
    return out;
}

void darwin_malloc_zone_register(Zone* zone) {
    const std::lock_guard guard(registry_lock);
    for (unsigned i = 0; i < zone_count; ++i) {
        if (zones[i] == zone) {
            report("zone %p registered twice\n", static_cast<void*>(zone));
            return;
        }
    }
    if (zone_count == kMaxZones) {
        report("no room to register zone %p\n", static_cast<void*>(zone));
        return;
    }
    zones[zone_count++] = zone;
    publish_client_zones();
}

void darwin_malloc_zone_unregister(Zone* zone) {
    const std::lock_guard guard(registry_lock);
    for (unsigned i = 0; i < zone_count; ++i) {
        if (zones[i] != zone) continue;
        std::memmove(&zones[i], &zones[i + 1], (zone_count - i - 1) * sizeof(Zone*));
        zones[--zone_count] = nullptr;
        publish_client_zones();
        return;
    }
    report("malloc_zone_unregister: zone %p is not registered\n", static_cast<void*>(zone));
}

Zone* darwin_malloc_default_zone() { return &default_zone; }

Zone* darwin_malloc_default_purgeable_zone() {
    static std::once_flag once;
    std::call_once(once, [] { darwin_malloc_zone_register(&purgeable_zone); });
    return &purgeable_zone;
}

// A new zone over the host allocator; the size and flags hints are ignored.
Zone* darwin_malloc_create_zone(vm_address_t, unsigned) {
    Zone* zone = nullptr;
    {
        const std::lock_guard guard(registry_lock);
        Books& book = books();
        if (book.retired.empty()) {
            zone = new Zone(host_zone(nullptr, &host_destroy_created));
            book.created.insert(zone);
        } else {
            zone = book.retired.back();
            book.retired.pop_back();
            *zone = host_zone(nullptr, &host_destroy_created);
        }
    }
    darwin_malloc_zone_register(zone);
    return zone;
}

// Memory still allocated from a destroyed host-backed zone stays valid: all of
// them share the host allocator.
void darwin_malloc_destroy_zone(Zone* zone) {
    darwin_malloc_zone_unregister(zone);
    const char* name = nullptr;
    {
        const std::lock_guard guard(registry_lock);
        if (books().owned_names.erase(zone->zone_name) != 0) name = zone->zone_name;
    }
    if (zone->destroy != nullptr) zone->destroy(zone);
    std::free(const_cast<char*>(name));
}

// Only this task exists, so the task and reader are not consulted. Callers
// read the live registry array, unlocked, as on Darwin.
kern_return_t darwin_malloc_get_all_zones(unsigned, void*, vm_address_t** addresses, unsigned* count) {
    const std::lock_guard guard(registry_lock);
    if (addresses != nullptr) *addresses = reinterpret_cast<vm_address_t*>(zones);
    if (count != nullptr) *count = zone_count;
    return kKernSuccess;
}

const char* darwin_malloc_get_zone_name(Zone* zone) { return zone->zone_name; }

// The copy is the host's; a name this call didn't allocate is never freed.
void darwin_malloc_set_zone_name(Zone* zone, const char* name) {
    char* copy = name != nullptr ? strdup(name) : nullptr;
    const char* old = nullptr;
    {
        const std::lock_guard guard(registry_lock);
        Books& book = books();
        if (book.owned_names.erase(zone->zone_name) != 0) old = zone->zone_name;
        zone->zone_name = copy;
        if (copy != nullptr) book.owned_names.insert(copy);
    }
    std::free(const_cast<char*>(old));
}

// Darwin asks each zone in registry order. The host zones can't safely size a
// pointer they don't own, so they are asked last, as one: any 16-byte aligned
// pointer no Mach-O zone claims is taken to be the host's.
Zone* darwin_malloc_zone_from_ptr(const void* pointer) {
    if (pointer == nullptr) return nullptr;
    const Snapshot all = snapshot();
    Zone* host = nullptr;
    for (unsigned i = 0; i < all.count; ++i) {
        Zone* zone = all.zones[i];
        if (all.host[i]) {
            if (host == nullptr) host = zone;
            continue;
        }
        if (zone->version >= kClaimedAddressVersion && zone->claimed_address != nullptr &&
            !zone->claimed_address(zone, const_cast<void*>(pointer))) {
            continue;
        }
        if (zone->size != nullptr && zone->size(zone, pointer) != 0) return zone;
    }
    return reinterpret_cast<std::uintptr_t>(pointer) % kHostAlignment == 0 ? host : nullptr;
}

void* darwin_malloc_zone_malloc(Zone* zone, std::size_t size) {
    return size > kMaxSize ? nullptr : zone->malloc(zone, size);
}

void* darwin_malloc_zone_calloc(Zone* zone, std::size_t count, std::size_t size) {
    std::size_t total = 0;
    if (__builtin_mul_overflow(count, size, &total) || total > kMaxSize) return nullptr;
    return zone->calloc(zone, count, size);
}

void* darwin_malloc_zone_valloc(Zone* zone, std::size_t size) {
    return size > kMaxSize ? nullptr : zone->valloc(zone, size);
}

void* darwin_malloc_zone_realloc(Zone* zone, void* pointer, std::size_t size) {
    return size > kMaxSize ? nullptr : zone->realloc(zone, pointer, size);
}

void* darwin_malloc_zone_memalign(Zone* zone, std::size_t alignment, std::size_t size) {
    if (zone->version < kMemalignVersion || zone->memalign == nullptr) return nullptr;
    if (size > kMaxSize || alignment < sizeof(void*) || (alignment & (alignment - 1)) != 0) return nullptr;
    return zone->memalign(zone, alignment, size);
}

// libc++ frees blocks the client's operator new took from mimalloc, so free()
// must route them back to it.
struct Mimalloc {
    bool (*in_heap)(const void*) = nullptr;
    void (*release)(void*) = nullptr;
    std::size_t (*usable)(const void*) = nullptr;
    void* (*resize)(void*, std::size_t) = nullptr;
    void* (*allocate)(std::size_t) = nullptr;
    void* (*allocate_zeroed)(std::size_t, std::size_t) = nullptr;
};

const Mimalloc& mimalloc() {
    static std::atomic<const Mimalloc*> resolved{nullptr};
    static const Mimalloc none;
    if (const Mimalloc* ready = resolved.load()) return *ready;
    bool known = false;
    const auto in_heap = find_loaded_symbol("_mi_is_in_heap_region", &known);
    if (!known) return none;
    auto* found = new Mimalloc;
    const auto release = find_loaded_symbol("_mi_free", &known);
    const auto usable = find_loaded_symbol("_mi_usable_size", &known);
    const auto resize = find_loaded_symbol("_mi_realloc", &known);
    const auto allocate = find_loaded_symbol("_mi_malloc", &known);
    const auto allocate_zeroed = find_loaded_symbol("_mi_calloc", &known);
    if (in_heap && release && usable && resize && allocate && allocate_zeroed) {
        found->allocate = reinterpret_cast<void* (*)(std::size_t)>(*allocate);
        found->allocate_zeroed = reinterpret_cast<void* (*)(std::size_t, std::size_t)>(*allocate_zeroed);
        found->in_heap = reinterpret_cast<bool (*)(const void*)>(*in_heap);
        found->release = reinterpret_cast<void (*)(void*)>(*release);
        found->usable = reinterpret_cast<std::size_t (*)(const void*)>(*usable);
        found->resize = reinterpret_cast<void* (*)(void*, std::size_t)>(*resize);
    }
    resolved.store(found);
    return *found;
}

bool in_mimalloc(const void* pointer) {
    const Mimalloc& mi = mimalloc();
    return mi.in_heap != nullptr && mi.in_heap(pointer);
}

// The Mach-O zone (libmimalloc's) that owns a pointer, if any. Darwin's free
// finds the owner this way, because mimalloc memory reaches free() from
// libc++'s operator delete.
Zone* foreign_owner(const void* pointer) {
    const ClientZones* clients = published_clients.load(std::memory_order_acquire);
    if (clients == nullptr) return nullptr;
    for (unsigned i = 0; i < clients->count; ++i) {
        Zone* zone = clients->zones[i];
        if (zone->size != nullptr && zone->size(zone, pointer) != 0) return zone;
    }
    return nullptr;
}

// Once libmimalloc is loaded it is the process allocator, as its zone override
// makes it on macOS; the client checks that malloc lands in its heap.
void* darwin_malloc(std::size_t size) {
    const Mimalloc& mi = mimalloc();
    return mi.allocate != nullptr ? mi.allocate(size) : std::malloc(size);
}

void* darwin_calloc(std::size_t count, std::size_t size) {
    const Mimalloc& mi = mimalloc();
    return mi.allocate_zeroed != nullptr ? mi.allocate_zeroed(count, size) : std::calloc(count, size);
}

void darwin_free(void* pointer) {
    if (pointer == nullptr) return;
    if (in_mimalloc(pointer)) {
        mimalloc().release(pointer);
        return;
    }
    if (Zone* zone = foreign_owner(pointer)) {
        zone->free(zone, pointer);
        return;
    }
    std::free(pointer);
}

void* darwin_realloc(void* pointer, std::size_t size) {
    if (size == 0) size = 1;
    if (pointer != nullptr) {
        if (in_mimalloc(pointer)) return mimalloc().resize(pointer, size);
        if (Zone* zone = foreign_owner(pointer)) return zone->realloc(zone, pointer, size);
    }
    return std::realloc(pointer, size);
}

std::size_t darwin_malloc_size(const void* pointer) {
    if (pointer == nullptr) return 0;
    if (in_mimalloc(pointer)) return mimalloc().usable(pointer);
    if (Zone* zone = foreign_owner(pointer)) return zone->size(zone, pointer);
    return malloc_usable_size(const_cast<void*>(pointer));
}

void darwin_malloc_zone_free(Zone* zone, void* pointer) {
    if (pointer != nullptr) zone->free(zone, pointer);
}

unsigned darwin_malloc_zone_batch_malloc(Zone* zone, std::size_t size, void** results, unsigned requested) {
    if (zone->batch_malloc == nullptr || size > kMaxSize) return 0;
    return zone->batch_malloc(zone, size, results, requested);
}

void darwin_malloc_zone_batch_free(Zone* zone, void** pointers, unsigned count) {
    if (zone->batch_free != nullptr) {
        zone->batch_free(zone, pointers, count);
        return;
    }
    for (unsigned i = 0; i < count; ++i) darwin_malloc_zone_free(zone, pointers[i]);
}

// A null zone means every registered zone.
template <typename F>
void each_zone(Zone* zone, F f) {
    if (zone != nullptr) {
        f(zone);
        return;
    }
    const Snapshot all = snapshot();
    for (unsigned i = 0; i < all.count; ++i) f(all.zones[i]);
}

boolean_t darwin_malloc_zone_check(Zone* zone) {
    boolean_t ok = 1;
    each_zone(zone, [&](Zone* z) {
        if (z->introspect != nullptr && z->introspect->check != nullptr && !z->introspect->check(z)) ok = 0;
    });
    return ok;
}

void darwin_malloc_zone_print(Zone* zone, boolean_t verbose) {
    each_zone(zone, [&](Zone* z) {
        if (z->introspect != nullptr && z->introspect->print != nullptr) z->introspect->print(z, verbose);
    });
}

void darwin_malloc_zone_log(Zone* zone, void* address) {
    each_zone(zone, [&](Zone* z) {
        if (z->introspect != nullptr && z->introspect->log != nullptr) z->introspect->log(z, address);
    });
}

void darwin_malloc_zone_print_ptr_info(void* pointer) {
    if (pointer == nullptr) return;
    if (Zone* zone = darwin_malloc_zone_from_ptr(pointer)) {
        report("%p is in zone %p (%s)\n", pointer, static_cast<void*>(zone),
               zone->zone_name != nullptr ? zone->zone_name : "");
    } else {
        report("%p is in no zone\n", pointer);
    }
}

int darwin_malloc_jumpstart(std::uintptr_t) { return 0; }

// Darwin's fork calls these around fork(). The registry lock is held from
// prepare to parent or child, so no zone changes while every zone is locked.
void darwin_malloc_fork_prepare() {
    registry_lock.lock();
    for (unsigned i = 0; i < zone_count; ++i) {
        Zone* zone = zones[i];
        if (zone->introspect != nullptr && zone->introspect->force_lock != nullptr) zone->introspect->force_lock(zone);
    }
}

void darwin_malloc_fork_parent() {
    for (unsigned i = 0; i < zone_count; ++i) {
        Zone* zone = zones[i];
        if (zone->introspect != nullptr && zone->introspect->force_unlock != nullptr) {
            zone->introspect->force_unlock(zone);
        }
    }
    registry_lock.unlock();
}

void darwin_malloc_fork_child() {
    for (unsigned i = 0; i < zone_count; ++i) {
        Zone* zone = zones[i];
        if (zone->introspect == nullptr) continue;
        if (zone->version >= kReinitLockVersion && zone->introspect->reinit_lock != nullptr) {
            zone->introspect->reinit_lock(zone);
        } else if (zone->introspect->force_unlock != nullptr) {
            zone->introspect->force_unlock(zone);
        }
    }
    // The child's only thread is the one that locked it.
    registry_lock.unlock();
}

}  // namespace

void free_client_block(void* pointer) { darwin_free(pointer); }

bool client_heap(std::size_t* commit, std::size_t* peak_commit) {
    bool known = false;
    const auto info = find_loaded_symbol("_mi_process_info", &known);
    if (!info) return false;
    std::size_t ignored = 0;
    reinterpret_cast<void (*)(std::size_t*, std::size_t*, std::size_t*, std::size_t*, std::size_t*, std::size_t*,
                              std::size_t*, std::size_t*)>(*info)(&ignored, &ignored, &ignored, &ignored, &ignored,
                                                                  commit, peak_commit, &ignored);
    return true;
}

void register_malloc_zone(loader::HostLibrary& library) {
    define(library, "_malloc_create_zone", &darwin_malloc_create_zone);
    define(library, "_malloc_default_zone", &darwin_malloc_default_zone);
    define(library, "_malloc_default_purgeable_zone", &darwin_malloc_default_purgeable_zone);
    define(library, "_malloc_destroy_zone", &darwin_malloc_destroy_zone);
    define(library, "__malloc_fork_child", &darwin_malloc_fork_child);
    define(library, "__malloc_fork_parent", &darwin_malloc_fork_parent);
    define(library, "__malloc_fork_prepare", &darwin_malloc_fork_prepare);
    define(library, "_malloc_get_all_zones", &darwin_malloc_get_all_zones);
    define(library, "_malloc_get_zone_name", &darwin_malloc_get_zone_name);
    define(library, "_malloc_jumpstart", &darwin_malloc_jumpstart);
    define(library, "_malloc_printf", &darwin_malloc_printf);
    define(library, "_malloc_set_zone_name", &darwin_malloc_set_zone_name);
    define(library, "_malloc_zone_batch_free", &darwin_malloc_zone_batch_free);
    define(library, "_malloc_zone_batch_malloc", &darwin_malloc_zone_batch_malloc);
    define(library, "_malloc", &darwin_malloc);
    define(library, "_calloc", &darwin_calloc);
    define(library, "_free", &darwin_free);
    define(library, "_realloc", &darwin_realloc);
    define(library, "_malloc_size", &darwin_malloc_size);
    define(library, "_malloc_zone_calloc", &darwin_malloc_zone_calloc);
    define(library, "_malloc_zone_check", &darwin_malloc_zone_check);
    define(library, "_malloc_zone_free", &darwin_malloc_zone_free);
    define(library, "_malloc_zone_from_ptr", &darwin_malloc_zone_from_ptr);
    define(library, "_malloc_zone_log", &darwin_malloc_zone_log);
    define(library, "_malloc_zone_malloc", &darwin_malloc_zone_malloc);
    define(library, "_malloc_zone_memalign", &darwin_malloc_zone_memalign);
    define(library, "_malloc_zone_print", &darwin_malloc_zone_print);
    define(library, "_malloc_zone_print_ptr_info", &darwin_malloc_zone_print_ptr_info);
    define(library, "_malloc_zone_realloc", &darwin_malloc_zone_realloc);
    define(library, "_malloc_zone_register", &darwin_malloc_zone_register);
    define(library, "_malloc_zone_unregister", &darwin_malloc_zone_unregister);
    define(library, "_malloc_zone_valloc", &darwin_malloc_zone_valloc);
}

}  // namespace nightcap::darwin
