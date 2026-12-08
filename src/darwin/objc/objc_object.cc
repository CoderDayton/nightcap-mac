// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Instances, reference counts, the NSObject root class, autorelease pools,
// weak references and associated objects.

#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "nightcap/darwin/dispatch.h"
#include "objc_runtime.h"

namespace nightcap::darwin::objc {
namespace {

// Sits 16 bytes before every instance the runtime allocates.
struct Header {
    std::atomic<std::uint32_t> extra_count;  // retain count minus one
    std::atomic<std::uint32_t> state;
    std::uint64_t reserved;
};
constexpr std::uint32_t kDeallocating = 1;
constexpr std::uint32_t kHasWeak = 2;
constexpr std::uint32_t kHasAssociations = 4;

Header* header_of(Id object) { return reinterpret_cast<Header*>(object) - 1; }

std::mutex g_side_lock;
std::unordered_map<Id, std::vector<Id*>>& weak_table() {
    static auto* table = new std::unordered_map<Id, std::vector<Id*>>;
    return *table;
}
struct Association {
    Id value;
    std::uintptr_t policy;
};
std::unordered_map<Id, std::map<const void*, Association>>& association_table() {
    static auto* table = new std::unordered_map<Id, std::map<const void*, Association>>;
    return *table;
}

struct PoolRecord {
    pthread_t thread = pthread_self();
    std::atomic<std::size_t> pending{0};
    std::atomic<std::uint64_t> outside{0};
    std::atomic<std::uint64_t> client_pushes{0};
    std::atomic<std::uint64_t> client_pops{0};
    std::atomic<std::uint64_t> our_pushes{0};
    std::atomic<std::uint64_t> our_pops{0};
};
std::mutex g_pools_lock;
std::vector<PoolRecord*>& pool_records() {
    static auto* records = new std::vector<PoolRecord*>;
    return *records;
}
struct OutsideKey {
    std::string thread;
    const void* site;
    Class cls;
    bool operator==(const OutsideKey&) const = default;
};
struct OutsideHash {
    std::size_t operator()(const OutsideKey& k) const {
        return std::hash<std::string>{}(k.thread) ^ (std::hash<const void*>{}(k.site) * 31) ^
               (std::hash<const void*>{}(k.cls) * 131);
    }
};
const bool g_count_outside = std::getenv("NIGHTCAP_MEMORY_REPORT") != nullptr;
std::mutex g_outside_lock;
std::unordered_map<OutsideKey, std::uint64_t, OutsideHash>& outside_sites() {
    static auto* sites = new std::unordered_map<OutsideKey, std::uint64_t, OutsideHash>;
    return *sites;
}

thread_local Id t_returned = nullptr;

struct ThreadPool {
    std::vector<Id> items;
    std::vector<std::size_t> marks;
    PoolRecord* record = nullptr;
    bool gone = false;
    PoolRecord* ensure() {
        if (gone) return nullptr;
        if (record == nullptr) {
            record = new PoolRecord;
            const std::lock_guard guard(g_pools_lock);
            pool_records().push_back(record);
        }
        return record;
    }
    void note() {
        if (PoolRecord* r = ensure()) r->pending.store(items.size(), std::memory_order_relaxed);
    }
    void added(const void* site) {
        PoolRecord* r = ensure();
        if (r == nullptr) return;
        r->pending.store(items.size(), std::memory_order_relaxed);
        if (!marks.empty()) return;
        r->outside.fetch_add(1, std::memory_order_relaxed);
        if (!g_count_outside) return;
        char name[32] = "?";
        pthread_getname_np(pthread_self(), name, sizeof name);
        const Id object = items.back();
        const Class cls = is_block_object(object) || is_dispatch_object(object) ? nullptr : class_of(object);
        const std::lock_guard guard(g_outside_lock);
        last_outside = OutsideKey{name, site, cls};
        ++outside_sites()[last_outside];
    }
    void taken_back() {
        PoolRecord* r = ensure();
        if (r == nullptr) return;
        r->pending.store(items.size(), std::memory_order_relaxed);
        if (!marks.empty()) return;
        r->outside.fetch_sub(1, std::memory_order_relaxed);
        if (!g_count_outside) return;
        const std::lock_guard guard(g_outside_lock);
        if (auto it = outside_sites().find(last_outside); it != outside_sites().end() && it->second > 0) --it->second;
    }
    OutsideKey last_outside{};
    ~ThreadPool() {
        if (gettid() != getpid()) {
            for (;;) {
                if (t_returned != nullptr) {
                    items.push_back(t_returned);
                    t_returned = nullptr;
                }
                if (items.empty()) break;
                Id object = items.back();
                items.pop_back();
                release(object);
            }
        }
        gone = true;
        if (record == nullptr) return;
        const std::lock_guard guard(g_pools_lock);
        std::erase(pool_records(), record);
        delete record;
        record = nullptr;
    }
};
thread_local ThreadPool t_pool;

void flush_returned() {
    if (t_returned == nullptr) return;
    t_pool.items.push_back(t_returned);
    t_returned = nullptr;
    t_pool.added(nullptr);
}

bool skips_counting(Id object) {
    if (is_tagged(object)) return true;
    const Class cls = class_of(object);
    // Class objects are static: no Header sits before them.
    if (class_is_meta(cls)) return true;
    return is_realized(cls) && info_of(cls)->constants;
}

// Only instances from instance_create carry a Header.
bool has_header(Id object) {
    return !is_block_object(object) && !is_dispatch_object(object) && !skips_counting(object);
}

void run_cxx_destruct(Id object) {
    static const Sel destruct = sel_register(".cxx_destruct");
    for (Class cls = class_of(object); cls != nullptr; cls = cls->superclass) {
        if (!info_of(cls)->has_cxx_structors) continue;
        const auto& methods = info_of(cls)->methods;
        if (const auto it = methods.find(destruct); it != methods.end()) {
            reinterpret_cast<void (*)(Id, Sel)>(it->second.imp)(object, destruct);
        }
    }
}

Id nsobject_alloc(Class cls, Sel) { return instance_create(cls); }
Id nsobject_new(Class cls, Sel) {
    static const Sel init = sel_register("init");
    return send(send(reinterpret_cast<Id>(cls), sel_register("alloc")), init);
}
Id nsobject_init(Id self, Sel) { return self; }
void nsobject_dealloc(Id self, Sel) { instance_dispose(self); }
Id nsobject_retain(Id self, Sel) { return retain(self); }
void nsobject_release(Id self, Sel) { release(self); }
Id nsobject_autorelease(Id self, Sel) { return autorelease(self); }
std::uintptr_t nsobject_retain_count(Id self, Sel) { return retain_count(self); }
Id nsobject_self(Id self, Sel) { return self; }
Class nsobject_class(Id self, Sel) { return class_of(self); }
Class nsobject_class_class(Class self, Sel) { return self; }
Class nsobject_superclass(Class self, Sel) { return self->superclass; }
void nsobject_noop(Id, Sel) {}
bool nsobject_resolve(Class, Sel, Sel) { return false; }
std::uintptr_t nsobject_hash(Id self, Sel) { return reinterpret_cast<std::uintptr_t>(self); }
bool nsobject_is_equal(Id self, Sel, Id other) { return self == other; }
bool nsobject_is_kind(Id self, Sel, Class cls) { return class_inherits(class_of(self), cls); }
bool nsobject_is_member(Id self, Sel, Class cls) { return class_of(self) == cls; }
bool nsobject_responds(Id self, Sel, Sel sel) { return find_imp(class_of(self), sel) != nullptr; }
bool nsobject_conforms(Id self, Sel, Protocol* protocol) { return class_conforms(class_of(self), protocol); }
bool nsobject_class_responds(Class self, Sel, Sel sel) { return find_imp(self, sel) != nullptr; }
bool nsobject_class_conforms(Class self, Sel, Protocol* protocol) { return class_conforms(self, protocol); }
bool nsobject_class_inherits(Class self, Sel, Class other) { return class_inherits(self, other); }
Id nsobject_perform(Id self, Sel, Sel sel) { return send(self, sel); }
Id nsobject_perform1(Id self, Sel, Sel sel, Id a) { return send(self, sel, a); }
Id nsobject_perform2(Id self, Sel, Sel sel, Id a, Id b) { return send(self, sel, a, b); }
bool nsobject_is_proxy(Id, Sel) { return false; }
[[noreturn]] void nsobject_does_not_recognize(Id self, Sel, Sel sel) {
    const bool meta = class_is_meta(class_of(self));
    fatal("unrecognized selector %s%s sent to %s %p", meta ? "+" : "-", sel,
          class_name_of(meta ? reinterpret_cast<Class>(self) : class_of(self)), static_cast<void*>(self));
}
Id nsobject_copy(Id self, Sel) { return send(self, sel_register("copyWithZone:"), static_cast<void*>(nullptr)); }
Id nsobject_mutable_copy(Id self, Sel) {
    return send(self, sel_register("mutableCopyWithZone:"), static_cast<void*>(nullptr));
}
Id nsobject_class_alloc_zone(Class cls, Sel, void*) { return instance_create(cls); }

void add_instance(Class cls, const char* name, auto function, const char* types) {
    class_add_method(cls, sel_register(name), reinterpret_cast<Imp>(function), types);
}

}  // namespace

ClassRec g_nsobject_class{};
ClassRec g_nsobject_meta{};

namespace {
ClassRo g_nsobject_ro{kRoRoot, 8, 8, 0, nullptr, "NSObject", nullptr, nullptr, nullptr, nullptr, nullptr};
ClassRo g_nsobject_meta_ro{kRoMeta | kRoRoot, 40,      40,      0,       nullptr, "NSObject",
                           nullptr,           nullptr, nullptr, nullptr, nullptr};
}  // namespace

void register_root_class() {
    static std::once_flag once;
    std::call_once(once, [] {
        g_nsobject_class.isa = &g_nsobject_meta;
        g_nsobject_meta.isa = &g_nsobject_meta;
        g_nsobject_meta.superclass = &g_nsobject_class;
        g_nsobject_class.bits = reinterpret_cast<std::uintptr_t>(&g_nsobject_ro);
        g_nsobject_meta.bits = reinterpret_cast<std::uintptr_t>(&g_nsobject_meta_ro);
        class_bootstrap(&g_nsobject_class);
        Class cls = &g_nsobject_class;
        Class meta = &g_nsobject_meta;
        add_instance(cls, "init", nsobject_init, "@16@0:8");
        add_instance(cls, "dealloc", nsobject_dealloc, "v16@0:8");
        add_instance(cls, "retain", nsobject_retain, "@16@0:8");
        add_instance(cls, "release", nsobject_release, "Vv16@0:8");
        add_instance(cls, "autorelease", nsobject_autorelease, "@16@0:8");
        add_instance(cls, "retainCount", nsobject_retain_count, "Q16@0:8");
        add_instance(cls, "self", nsobject_self, "@16@0:8");
        add_instance(cls, "class", nsobject_class, "#16@0:8");
        add_instance(cls, "hash", nsobject_hash, "Q16@0:8");
        add_instance(cls, "isEqual:", nsobject_is_equal, "c24@0:8@16");
        add_instance(cls, "isKindOfClass:", nsobject_is_kind, "c24@0:8#16");
        add_instance(cls, "isMemberOfClass:", nsobject_is_member, "c24@0:8#16");
        add_instance(cls, "respondsToSelector:", nsobject_responds, "c24@0:8:16");
        add_instance(cls, "conformsToProtocol:", nsobject_conforms, "c24@0:8@16");
        add_instance(cls, "performSelector:", nsobject_perform, "@24@0:8:16");
        add_instance(cls, "performSelector:withObject:", nsobject_perform1, "@32@0:8:16@24");
        add_instance(cls, "performSelector:withObject:withObject:", nsobject_perform2, "@40@0:8:16@24@32");
        add_instance(cls, "isProxy", nsobject_is_proxy, "c16@0:8");
        add_instance(cls, "doesNotRecognizeSelector:", nsobject_does_not_recognize, "v24@0:8:16");
        add_instance(cls, "copy", nsobject_copy, "@16@0:8");
        add_instance(cls, "mutableCopy", nsobject_mutable_copy, "@16@0:8");
        add_instance(meta, "alloc", nsobject_alloc, "@16@0:8");
        add_instance(meta, "allocWithZone:", nsobject_class_alloc_zone, "@24@0:8^{_NSZone=}16");
        add_instance(meta, "new", nsobject_new, "@16@0:8");
        add_instance(meta, "class", nsobject_class_class, "#16@0:8");
        add_instance(meta, "superclass", nsobject_superclass, "#16@0:8");
        add_instance(meta, "load", nsobject_noop, "v16@0:8");
        add_instance(meta, "initialize", nsobject_noop, "v16@0:8");
        add_instance(meta, "resolveInstanceMethod:", nsobject_resolve, "c24@0:8:16");
        add_instance(meta, "resolveClassMethod:", nsobject_resolve, "c24@0:8:16");
        add_instance(meta, "instancesRespondToSelector:", nsobject_class_responds, "c24@0:8:16");
        add_instance(meta, "conformsToProtocol:", nsobject_class_conforms, "c24@0:8@16");
        add_instance(meta, "isSubclassOfClass:", nsobject_class_inherits, "c24@0:8#16");
        add_instance(meta, "doesNotRecognizeSelector:", nsobject_does_not_recognize, "v24@0:8:16");
        add_instance(meta, "retain", nsobject_self, "@16@0:8");
        add_instance(meta, "release", nsobject_noop, "Vv16@0:8");
        add_instance(meta, "autorelease", nsobject_self, "@16@0:8");
        add_instance(meta, "hash", nsobject_hash, "Q16@0:8");
        add_instance(meta, "isEqual:", nsobject_is_equal, "c24@0:8@16");
    });
}

Id instance_create(Class cls, std::size_t extra) {
    const std::size_t size = class_instance_size(cls) + extra;
    void* memory = std::calloc(1, sizeof(Header) + size);
    if (memory == nullptr) return nullptr;
    Id object = reinterpret_cast<Id>(static_cast<Header*>(memory) + 1);
    object->isa = cls;
    info_of(cls)->live.fetch_add(1, std::memory_order_relaxed);
    if (info_of(cls)->has_cxx_structors) {
        static const Sel construct = sel_register(".cxx_construct");
        std::vector<Class> chain;
        for (Class c = cls; c != nullptr; c = c->superclass) chain.push_back(c);
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            if (!info_of(*it)->has_cxx_structors) continue;
            const auto& methods = info_of(*it)->methods;
            if (const auto found = methods.find(construct); found != methods.end()) {
                reinterpret_cast<Id (*)(Id, Sel)>(found->second.imp)(object, construct);
            }
        }
    }
    return object;
}

void instance_dispose(Id object) {
    if (object == nullptr || is_tagged(object)) return;
    Header* header = header_of(object);
    const std::uint32_t state = header->state.load();
    if ((state & kHasWeak) != 0) clear_weak_references(object);
    if ((state & kHasAssociations) != 0) remove_associations(object);
    run_cxx_destruct(object);
    if (is_realized(object->isa)) info_of(object->isa)->live.fetch_sub(1, std::memory_order_relaxed);
    std::free(header);
}

Id retain(Id object) {
    if (object == nullptr || is_tagged(object)) return object;
    if (is_block_object(object)) return static_cast<Id>(block_copy(object));
    if (is_dispatch_object(object)) {
        retain_object(object);
        return object;
    }
    if (skips_counting(object)) return object;
    header_of(object)->extra_count.fetch_add(1, std::memory_order_relaxed);
    return object;
}

void release(Id object) {
    if (object == nullptr || is_tagged(object)) return;
    if (is_block_object(object)) {
        block_release(object);
        return;
    }
    if (is_dispatch_object(object)) {
        release_object(object);
        return;
    }
    if (skips_counting(object)) return;
    Header* header = header_of(object);
    for (;;) {
        std::uint32_t count = header->extra_count.load(std::memory_order_relaxed);
        while (count != 0) {
            if (header->extra_count.compare_exchange_weak(count, count - 1, std::memory_order_acq_rel)) return;
        }
        if ((header->state.load() & kHasWeak) == 0) {
            if ((header->state.fetch_or(kDeallocating) & kDeallocating) != 0) return;
            break;
        }
        // weak_load_retained may revive the object under g_side_lock: decide there.
        const std::lock_guard guard(g_side_lock);
        if (header->extra_count.load() != 0) continue;
        if ((header->state.fetch_or(kDeallocating) & kDeallocating) != 0) return;
        break;
    }
    static const Sel dealloc = sel_register("dealloc");
    send<void>(object, dealloc);
}

std::uint32_t retain_count(Id object) {
    if (object == nullptr || skips_counting(object)) return ~0u;
    return header_of(object)->extra_count.load() + 1;
}

Id autorelease(Id object, const void* site) {
    if (object != nullptr && !is_tagged(object)) {
        t_pool.items.push_back(object);
        t_pool.added(site);
    }
    return object;
}

Id autorelease(Id object) { return autorelease(object, __builtin_return_address(0)); }

Id take_autoreleased(Id object) {
    if (object == nullptr || is_tagged(object)) return object;
    if (object == t_returned) {
        t_returned = nullptr;
        return object;
    }
    if (!t_pool.items.empty() && t_pool.items.back() == object) {
        t_pool.items.pop_back();
        t_pool.taken_back();
        return object;
    }
    return retain(object);
}

Id claim_return(Id object, bool owned) {
    if (object != nullptr && object == t_returned) {
        t_returned = nullptr;
        if (!owned) release(object);
        return object;
    }
    return owned ? retain(object) : object;
}

Id claim_owned(Id object) { return claim_return(object, true); }
Id claim_unowned(Id object) { return claim_return(object, false); }

bool caller_claims(const void* return_address) {
    const auto* code = static_cast<const std::uint8_t*>(return_address);
    if (code == nullptr || code[0] != 0x48 || code[1] != 0x89 || code[2] != 0xc7) return false;
    std::int32_t offset = 0;
    const std::uint8_t* slot = nullptr;
    if (code[3] == 0xe8) {
        std::memcpy(&offset, code + 4, sizeof offset);
        const std::uint8_t* stub = code + 8 + offset;
        if (stub[0] != 0xff || stub[1] != 0x25) return false;
        std::memcpy(&offset, stub + 2, sizeof offset);
        slot = stub + 6 + offset;
    } else if (code[3] == 0xff && code[4] == 0x15) {
        std::memcpy(&offset, code + 5, sizeof offset);
        slot = code + 9 + offset;
    } else {
        return false;
    }
    void* target = nullptr;
    std::memcpy(&target, slot, sizeof target);
    return target == reinterpret_cast<void*>(&claim_owned) || target == reinterpret_cast<void*>(&claim_unowned);
}

std::mutex g_pooled_lock;
std::unordered_map<const void*, std::uint64_t>& pooled_sites() {
    static auto* sites = new std::unordered_map<const void*, std::uint64_t>;
    return *sites;
}
const bool g_count_pooled = std::getenv("NIGHTCAP_MEMORY_REPORT") != nullptr;

std::vector<std::pair<const void*, std::uint64_t>> pooled_returns(std::size_t top) {
    std::vector<std::pair<const void*, std::uint64_t>> out;
    {
        const std::lock_guard guard(g_pooled_lock);
        out.assign(pooled_sites().begin(), pooled_sites().end());
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    if (out.size() > top) out.resize(top);
    return out;
}

std::vector<OutsidePool> outside_pool_sites(std::size_t top) {
    std::vector<OutsidePool> out;
    {
        const std::lock_guard guard(g_outside_lock);
        for (const auto& [key, count] : outside_sites()) {
            out.push_back({key.thread, key.site, key.cls != nullptr ? class_name_of(key.cls) : "(block)", count});
        }
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.count > b.count; });
    if (out.size() > top) out.resize(top);
    return out;
}

Id autorelease_return(Id object, const void* return_address) {
    if (object == nullptr || is_tagged(object)) return object;
    if (!caller_claims(return_address)) {
        if (g_count_pooled) {
            const std::lock_guard guard(g_pooled_lock);
            ++pooled_sites()[return_address];
        }
        return autorelease(object, return_address);
    }
    flush_returned();
    t_returned = object;
    return object;
}

void* pool_push_from(bool client) {
    flush_returned();
    if (PoolRecord* r = t_pool.ensure())
        (client ? r->client_pushes : r->our_pushes).fetch_add(1, std::memory_order_relaxed);
    t_pool.marks.push_back(t_pool.items.size());
    return reinterpret_cast<void*>(t_pool.items.size() + 1);
}

void* pool_push() { return pool_push_from(false); }
void* client_pool_push() { return pool_push_from(true); }

void pool_pop_from(void* token, bool client);
void pool_pop(void* token) { pool_pop_from(token, false); }
void client_pool_pop(void* token) { pool_pop_from(token, true); }

void pool_pop_from(void* token, bool client) {
    const std::size_t mark = reinterpret_cast<std::size_t>(token) - 1;
    flush_returned();
    if (PoolRecord* r = t_pool.ensure())
        (client ? r->client_pops : r->our_pops).fetch_add(1, std::memory_order_relaxed);
    while (!t_pool.marks.empty() && t_pool.marks.back() >= mark) t_pool.marks.pop_back();
    if (t_pool.items.size() <= mark) return;
    while (t_pool.items.size() > mark) {
        Id object = t_pool.items.back();
        t_pool.items.pop_back();
        release(object);
    }
    t_pool.note();
}

std::vector<PoolActivity> pool_activity() {
    std::vector<PoolActivity> out;
    const std::lock_guard guard(g_pools_lock);
    for (const PoolRecord* record : pool_records()) {
        PoolActivity a;
        a.pending = record->pending.load(std::memory_order_relaxed);
        a.outside = record->outside.load(std::memory_order_relaxed);
        a.client_pushes = record->client_pushes.load(std::memory_order_relaxed);
        a.client_pops = record->client_pops.load(std::memory_order_relaxed);
        a.our_pushes = record->our_pushes.load(std::memory_order_relaxed);
        a.our_pops = record->our_pops.load(std::memory_order_relaxed);
        if (a.pending == 0 && a.outside == 0) continue;
        char name[32] = "?";
        pthread_getname_np(record->thread, name, sizeof(name));
        a.thread = name;
        out.push_back(std::move(a));
    }
    return out;
}

void clear_weak_references(Id object) {
    const std::lock_guard guard(g_side_lock);
    const auto it = weak_table().find(object);
    if (it == weak_table().end()) return;
    for (Id* location : it->second) *location = nullptr;
    weak_table().erase(it);
}

void remove_associations(Id object) {
    std::map<const void*, Association> doomed;
    {
        const std::lock_guard guard(g_side_lock);
        const auto it = association_table().find(object);
        if (it == association_table().end()) return;
        doomed = std::move(it->second);
        association_table().erase(it);
    }
    for (const auto& [key, association] : doomed) {
        if ((association.policy & 1) != 0) release(association.value);
    }
}

Id weak_store(Id* location, Id object) {
    const std::lock_guard guard(g_side_lock);
    if (*location != nullptr && has_header(*location)) {
        auto& old = weak_table()[*location];
        for (auto it = old.begin(); it != old.end(); ++it) {
            if (*it == location) {
                old.erase(it);
                break;
            }
        }
    }
    *location = object;
    if (object != nullptr && has_header(object)) {
        weak_table()[object].push_back(location);
        header_of(object)->state.fetch_or(kHasWeak);
    }
    return object;
}

Id weak_load_retained(Id* location) {
    const std::lock_guard guard(g_side_lock);
    Id object = *location;
    if (object == nullptr) return nullptr;
    if (!has_header(object)) return retain(object);
    if ((header_of(object)->state.load() & kDeallocating) != 0) return nullptr;
    return retain(object);
}

void association_set(Id object, const void* key, Id value, std::uintptr_t policy) {
    if (is_tagged(object)) return;
    Association previous{nullptr, 0};
    {
        const std::lock_guard guard(g_side_lock);
        auto& map = association_table()[object];
        if (const auto it = map.find(key); it != map.end()) previous = it->second;
        if (value == nullptr) {
            map.erase(key);
        } else {
            if ((policy & 1) != 0) retain(value);
            map.insert_or_assign(key, Association{value, policy});
            if (has_header(object)) header_of(object)->state.fetch_or(kHasAssociations);
        }
    }
    if (previous.value != nullptr && (previous.policy & 1) != 0) release(previous.value);
}

Id association_get(Id object, const void* key) {
    const std::lock_guard guard(g_side_lock);
    const auto it = association_table().find(object);
    if (it == association_table().end()) return nullptr;
    const auto found = it->second.find(key);
    return found == it->second.end() ? nullptr : found->second.value;
}

}  // namespace nightcap::darwin::objc
