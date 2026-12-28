// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <sys/mman.h>

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "objc_call.h"
#include "objc_runtime.h"

namespace nightcap::darwin::objc {
namespace {

std::recursive_mutex g_lock;

struct StringHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view text) const { return std::hash<std::string_view>{}(text); }
};

std::unordered_set<std::string, StringHash, std::equal_to<>>& selector_table() {
    static auto* table = new std::unordered_set<std::string, StringHash, std::equal_to<>>;
    return *table;
}

std::unordered_map<std::string, Class, StringHash, std::equal_to<>>& class_table() {
    static auto* table = new std::unordered_map<std::string, Class, StringHash, std::equal_to<>>;
    return *table;
}

std::unordered_map<std::string, Protocol*, StringHash, std::equal_to<>>& protocol_table() {
    static auto* table = new std::unordered_map<std::string, Protocol*, StringHash, std::equal_to<>>;
    return *table;
}

std::unordered_set<const void*>& known_classes() {
    static auto* set = new std::unordered_set<const void*>;
    return *set;
}

struct ImageRecord {
    std::vector<Class> classes;
    std::vector<Category*> categories;
};
MapStats g_stats;

// Class state and cache tables live as long as the process. Class images
// are mapped memory that leak checkers don't scan, so they are held here.
std::vector<ClassInfo*>& all_infos() {
    static auto* infos = new std::vector<ClassInfo*>;
    return *infos;
}
std::vector<CacheTable*>& all_caches() {
    static auto* tables = new std::vector<CacheTable*>;
    return *tables;
}

std::unordered_map<std::uintptr_t, ImageRecord>& image_records() {
    static auto* map = new std::unordered_map<std::uintptr_t, ImageRecord>;
    return *map;
}

// Writes into sections the loader may have sealed read-only.
void make_writable(const void* address, std::size_t size) {
    const std::uintptr_t page = 4096;
    const std::uintptr_t begin = reinterpret_cast<std::uintptr_t>(address) & ~(page - 1);
    const std::uintptr_t end = (reinterpret_cast<std::uintptr_t>(address) + size + page - 1) & ~(page - 1);
    mprotect(reinterpret_cast<void*>(begin), end - begin, PROT_READ | PROT_WRITE);
}

template <typename T>
const T* entry_at(const void* list, std::uint32_t index, std::uint32_t entsize) {
    return reinterpret_cast<const T*>(reinterpret_cast<const char*>(list) + 8 + std::size_t{index} * entsize);
}

// Appends a method list's entries to out, with interned selectors.
void read_methods(const MethodList* list, std::vector<MethodEntry>& out) {
    if (list == nullptr) return;
    const std::uint32_t entsize = list->entsize_and_flags & kEntsizeMask;
    if ((list->entsize_and_flags & kSmallMethodList) != 0) {
        struct Small {
            std::int32_t name, types, imp;
        };
        for (std::uint32_t i = 0; i < list->count; ++i) {
            const auto* m = entry_at<Small>(list, i, entsize);
            const auto at = [](const std::int32_t* field) { return reinterpret_cast<const char*>(field) + *field; };
            const char* const* slot = reinterpret_cast<const char* const*>(at(&m->name));
            out.push_back({sel_register(*slot), at(&m->types), reinterpret_cast<Imp>(const_cast<char*>(at(&m->imp)))});
        }
        return;
    }
    for (std::uint32_t i = 0; i < list->count; ++i) {
        const auto* m = entry_at<Method>(list, i, entsize);
        out.push_back({sel_register(m->name), m->types, m->imp});
    }
}

void read_protocols(const ProtocolList* list, std::vector<Protocol*>& out) {
    if (list == nullptr) return;
    const auto* entries = reinterpret_cast<Protocol* const*>(reinterpret_cast<const char*>(list) + 8);
    for (std::uintptr_t i = 0; i < list->count; ++i) out.push_back(entries[i]);
}

CacheTable* make_cache(std::size_t buckets) {
    auto* table = static_cast<CacheTable*>(std::calloc(1, sizeof(CacheTable) + (buckets - 1) * sizeof(Bucket)));
    table->mask_bytes = (buckets - 1) * sizeof(Bucket);
    all_caches().push_back(table);
    return table;
}

CacheTable* const g_empty_cache = make_cache(1);

// Cache fills are guarded by g_lock; the stubs read without it.
void cache_insert(Class cls, Sel sel, Imp imp) {
    CacheTable* table = cls->cache;
    const std::size_t buckets = table->mask_bytes / sizeof(Bucket) + 1;
    std::size_t used = 0;
    for (std::size_t i = 0; i < buckets; ++i) used += table->buckets[i].sel != nullptr;
    if (table == g_empty_cache || (used + 1) * 4 > buckets * 3) {
        const std::size_t grown = table == g_empty_cache ? 8 : buckets * 2;
        CacheTable* fresh = make_cache(grown);
        for (std::size_t i = 0; i < buckets; ++i) {
            const Bucket& b = table->buckets[i];
            if (b.sel == nullptr) continue;
            std::size_t at = ((reinterpret_cast<std::uintptr_t>(b.sel) << 1) & fresh->mask_bytes) / sizeof(Bucket);
            while (fresh->buckets[at].sel != nullptr) at = (at + 1) % grown;
            fresh->buckets[at] = b;
        }
        table = fresh;
        __atomic_store_n(&cls->cache, table, __ATOMIC_RELEASE);
    }
    const std::size_t count = table->mask_bytes / sizeof(Bucket) + 1;
    std::size_t at = ((reinterpret_cast<std::uintptr_t>(sel) << 1) & table->mask_bytes) / sizeof(Bucket);
    while (table->buckets[at].sel != nullptr && table->buckets[at].sel != sel) at = (at + 1) % count;
    // imp first: a reader that sees the selector must see its imp.
    __atomic_store_n(&table->buckets[at].imp, imp, __ATOMIC_RELEASE);
    __atomic_store_n(&table->buckets[at].sel, sel, __ATOMIC_RELEASE);
}

const MethodEntry* find_entry(Class cls, Sel sel) {
    for (; cls != nullptr; cls = cls->superclass) {
        if (!is_realized(cls)) return nullptr;
        const auto& methods = info_of(cls)->methods;
        if (const auto it = methods.find(sel); it != methods.end()) return &it->second;
    }
    return nullptr;
}

// Instance variables move when the superclass is larger than the one the
// class was compiled against.
void slide_ivars(ClassInfo& info, std::uint32_t delta) {
    for (Ivar* ivar : info.ivars) {
        if (ivar->offset != nullptr) {
            make_writable(ivar->offset, sizeof(*ivar->offset));
            *ivar->offset += static_cast<std::int32_t>(delta);
        }
    }
    info.instance_start += delta;
    info.instance_size += delta;
}

bool realize(Class cls) {
    if (is_realized(cls)) return true;
    if (cls->superclass != nullptr && !is_realized(cls->superclass) &&
        (!class_is_known(cls->superclass) || !realize(cls->superclass))) {
        return false;
    }
    const auto* ro = reinterpret_cast<const ClassRo*>(cls->bits & kPointerMask);
    auto* info = new ClassInfo;
    all_infos().push_back(info);
    info->cls = cls;
    info->ro = ro;
    info->name = ro->name != nullptr ? ro->name : "";
    info->meta = (ro->flags & kRoMeta) != 0;
    info->has_cxx_structors = (ro->flags & kRoHasCxxStructors) != 0;
    info->instance_start = ro->instance_start;
    info->instance_size = ro->instance_size;
    std::vector<MethodEntry> methods;
    read_methods(ro->base_methods, methods);
    for (const MethodEntry& m : methods) info->methods.try_emplace(m.sel, m);
    read_protocols(ro->base_protocols, info->protocols);
    if (ro->ivars != nullptr) {
        const std::uint32_t entsize = ro->ivars->entsize_and_flags & kEntsizeMask;
        for (std::uint32_t i = 0; i < ro->ivars->count; ++i) {
            info->ivars.push_back(const_cast<Ivar*>(entry_at<Ivar>(ro->ivars, i, entsize)));
        }
    }
    if (cls->superclass != nullptr && !info->meta) {
        const ClassInfo* super = info_of(cls->superclass);
        if (super->instance_size > info->instance_start)
            slide_ivars(*info, super->instance_size - info->instance_start);
    }
    cls->cache = g_empty_cache;
    cls->bits = reinterpret_cast<std::uintptr_t>(info) | kRealizedBit;
    return true;
}

void attach_category(Category* category) {
    Class cls = category->cls;
    std::vector<MethodEntry> methods;
    read_methods(category->instance_methods, methods);
    for (const MethodEntry& m : methods) info_of(cls)->methods.insert_or_assign(m.sel, m);
    methods.clear();
    read_methods(category->class_methods, methods);
    for (const MethodEntry& m : methods) info_of(cls->isa)->methods.insert_or_assign(m.sel, m);
    read_protocols(category->protocols, info_of(cls)->protocols);
}

void register_class(Class cls) {
    known_classes().insert(cls);
    known_classes().insert(cls->isa);
}

}  // namespace

void fatal(const char* format, ...) {
    std::fputs("nightcap objc: ", stderr);
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
    std::fputc('\n', stderr);
    std::abort();
}

Sel sel_register(const char* name) {
    if (name == nullptr) return nullptr;
    struct Recent {
        const char* from = nullptr;
        Sel sel = nullptr;
    };
    thread_local std::array<Recent, 256> recent{};
    Recent& hit = recent[(reinterpret_cast<std::uintptr_t>(name) * 0x9E3779B97F4A7C15ULL) >> 56];
    if (hit.from == name && std::strcmp(hit.sel, name) == 0) return hit.sel;
    const std::lock_guard guard(g_lock);
    const Sel sel = selector_table().emplace(name).first->c_str();
    hit = {name, sel};
    return sel;
}

bool class_is_known(const void* candidate) {
    const std::lock_guard guard(g_lock);
    return known_classes().contains(candidate);
}

Class class_named(const char* name) {
    const std::lock_guard guard(g_lock);
    const auto it = class_table().find(name);
    return it == class_table().end() ? nullptr : it->second;
}

Class class_super(Class cls) { return cls->superclass; }
const char* class_name_of(Class cls) { return is_realized(cls) ? info_of(cls)->name.c_str() : ro_of(cls)->name; }
bool class_is_meta(Class cls) { return (ro_of(cls)->flags & kRoMeta) != 0; }

bool class_inherits(Class cls, Class ancestor) {
    for (; cls != nullptr; cls = cls->superclass) {
        if (cls == ancestor) return true;
    }
    return false;
}

std::size_t class_instance_size(Class cls) { return info_of(cls)->instance_size; }

std::vector<std::pair<std::string, std::int64_t>> live_instances() {
    std::vector<std::pair<std::string, std::int64_t>> out;
    const std::lock_guard guard(g_lock);
    for (const auto& [name, cls] : class_table()) {
        if (!is_realized(cls)) continue;
        const std::int64_t live = info_of(cls)->live.load(std::memory_order_relaxed);
        if (live != 0) out.emplace_back(name, live);
    }
    return out;
}

const MethodEntry* class_find_method(Class cls, Sel sel) {
    const std::lock_guard guard(g_lock);
    return find_entry(cls, sel);
}

Ivar* class_find_ivar(Class cls, const char* name) {
    for (; cls != nullptr; cls = cls->superclass) {
        for (Ivar* ivar : info_of(cls)->ivars) {
            if (std::strcmp(ivar->name, name) == 0) return ivar;
        }
    }
    return nullptr;
}

bool protocol_conforms(const Protocol* protocol, const Protocol* other) {
    if (protocol == other) return true;
    if (protocol == nullptr || other == nullptr) return false;
    if (std::strcmp(protocol->name, other->name) == 0) return true;
    std::vector<Protocol*> parents;
    read_protocols(protocol->protocols, parents);
    for (const Protocol* parent : parents) {
        if (protocol_conforms(parent, other)) return true;
    }
    return false;
}

bool class_conforms(Class cls, const Protocol* protocol) {
    for (; cls != nullptr; cls = cls->superclass) {
        for (const Protocol* adopted : info_of(cls)->protocols) {
            if (protocol_conforms(adopted, protocol)) return true;
        }
    }
    return false;
}

void flush_caches() {
    const std::lock_guard guard(g_lock);
    for (const void* known : known_classes()) {
        auto* cls = const_cast<ClassRec*>(static_cast<const ClassRec*>(known));
        if (is_realized(cls)) __atomic_store_n(&cls->cache, g_empty_cache, __ATOMIC_RELEASE);
    }
}

Imp cached_imp(Class cls, Sel sel) {
    const CacheTable* table = __atomic_load_n(&cls->cache, __ATOMIC_ACQUIRE);
    const std::uint64_t mask = table->mask_bytes;
    std::uint64_t offset = (reinterpret_cast<std::uintptr_t>(sel) << 1) & mask;
    for (std::uint64_t probes = 0; probes <= mask / sizeof(Bucket); ++probes) {
        const Bucket& bucket = table->buckets[offset / sizeof(Bucket)];
        const Sel found = __atomic_load_n(&bucket.sel, __ATOMIC_ACQUIRE);
        if (found == sel) return __atomic_load_n(&bucket.imp, __ATOMIC_RELAXED);
        if (found == nullptr) return nullptr;
        offset = (offset + sizeof(Bucket)) & mask;
    }
    return nullptr;
}

Imp find_imp(Class cls, Sel sel) {
    const std::lock_guard guard(g_lock);
    const MethodEntry* entry = find_entry(cls, sel);
    return entry != nullptr ? entry->imp : nullptr;
}

bool class_add_method(Class cls, Sel sel, Imp imp, const char* types) {
    const std::lock_guard guard(g_lock);
    const bool added = info_of(cls)->methods.try_emplace(sel, MethodEntry{sel, types, imp}).second;
    if (added) flush_caches();
    return added;
}

Imp class_replace_method(Class cls, Sel sel, Imp imp, const char* types) {
    const std::lock_guard guard(g_lock);
    auto [it, added] = info_of(cls)->methods.try_emplace(sel, MethodEntry{sel, types, imp});
    const Imp previous = added ? nullptr : std::exchange(it->second.imp, imp);
    flush_caches();
    return previous;
}

Imp method_set_imp(const MethodEntry* method, Imp imp) {
    const std::lock_guard guard(g_lock);
    const Imp previous = std::exchange(const_cast<MethodEntry*>(method)->imp, imp);
    flush_caches();
    return previous;
}

Class class_allocate_pair(Class superclass, const char* name, std::size_t extra) {
    const std::lock_guard guard(g_lock);
    if (class_table().contains(name)) return nullptr;
    (void)extra;
    auto* cls = new ClassRec{};
    auto* meta = new ClassRec{};
    auto* ro = new ClassRo{};
    auto* meta_ro = new ClassRo{};
    char* owned = strdup(name);
    const ClassInfo* super = superclass != nullptr ? info_of(superclass) : nullptr;
    ro->name = meta_ro->name = owned;
    ro->instance_start = ro->instance_size = super != nullptr ? super->instance_size : sizeof(void*);
    meta_ro->flags = kRoMeta;
    meta_ro->instance_start = meta_ro->instance_size = sizeof(ClassRec);
    if (superclass == nullptr) ro->flags |= kRoRoot, meta_ro->flags |= kRoRoot;
    cls->superclass = superclass;
    meta->superclass = superclass != nullptr ? superclass->isa : cls;
    cls->isa = meta;
    meta->isa = superclass != nullptr ? superclass->isa->isa : meta;
    cls->bits = reinterpret_cast<std::uintptr_t>(ro);
    meta->bits = reinterpret_cast<std::uintptr_t>(meta_ro);
    cls->cache = meta->cache = g_empty_cache;
    // The class first: a root metaclass's superclass is the class itself.
    if (!realize(cls) || !realize(meta)) fatal("cannot allocate class %s", name);
    return cls;
}

bool class_add_ivar(Class cls, const char* name, std::size_t size, std::uint8_t alignment, const char* types) {
    const std::lock_guard guard(g_lock);
    ClassInfo& info = *info_of(cls);
    const std::size_t align = std::size_t{1} << alignment;
    const std::size_t offset = (info.instance_size + align - 1) & ~(align - 1);
    auto* ivar = new Ivar{
        new std::int32_t(static_cast<std::int32_t>(offset)), strdup(name), types, alignment,
        static_cast<std::uint32_t>(size)};
    info.ivars.push_back(ivar);
    info.instance_size = static_cast<std::uint32_t>(offset + size);
    return true;
}

void class_bootstrap(Class cls) {
    const std::lock_guard guard(g_lock);
    register_class(cls);
    if (!realize(cls) || !realize(cls->isa)) fatal("cannot bootstrap class");
    class_table().insert_or_assign(info_of(cls)->name, cls);
}

void class_register_pair(Class cls) {
    const std::lock_guard guard(g_lock);
    register_class(cls);
    class_table().insert_or_assign(info_of(cls)->name, cls);
}

MapStats map_stats() {
    const std::lock_guard guard(g_lock);
    return g_stats;
}

namespace {

struct PendingClass {
    std::uintptr_t header;
    Class cls;
};
struct PendingCategory {
    std::uintptr_t header;
    Category* category;
};

std::vector<PendingClass>& pending_classes() {
    static std::vector<PendingClass> list;
    return list;
}
std::vector<PendingCategory>& pending_categories() {
    static std::vector<PendingCategory> list;
    return list;
}

// Retries everything still waiting on a superclass or target class, which a
// later image may now supply.
void settle_pending() {
    auto& classes = pending_classes();
    for (bool progress = true; progress && !classes.empty();) {
        progress = false;
        std::vector<PendingClass> rest;
        for (const PendingClass& entry : classes) {
            const Class cls = entry.cls;
            if ((cls->isa != nullptr && !is_realized(cls->isa) && !realize(cls->isa)) || !realize(cls)) {
                rest.push_back(entry);
                continue;
            }
            class_table().insert_or_assign(info_of(cls)->name, cls);
            image_records()[entry.header].classes.push_back(cls);
            ++g_stats.realized;
            progress = true;
        }
        classes = std::move(rest);
    }
    std::erase_if(pending_categories(), [](const PendingCategory& entry) {
        if (!class_is_known(entry.category->cls) || !is_realized(entry.category->cls)) return false;
        attach_category(entry.category);
        image_records()[entry.header].categories.push_back(entry.category);
        ++g_stats.attached;
        return true;
    });
    g_stats.unrealized.clear();
    for (const PendingClass& entry : classes) g_stats.unrealized.push_back(ro_of(entry.cls)->name);
}

}  // namespace

void map_image(const ImageSections& image) {
    const std::lock_guard guard(g_lock);
    image_records()[image.header];
    if (image.selrefs.size != 0) {
        auto* slots = reinterpret_cast<Sel*>(image.selrefs.address);
        make_writable(slots, image.selrefs.size);
        for (std::size_t i = 0; i < image.selrefs.size / sizeof(Sel); ++i) slots[i] = sel_register(slots[i]);
    }
    const auto* protocols = reinterpret_cast<Protocol* const*>(image.protolist.address);
    for (std::size_t i = 0; i < image.protolist.size / sizeof(void*); ++i) {
        Protocol* protocol = protocols[i];
        make_writable(protocol, sizeof(Protocol));
        protocol->isa = nullptr;
        protocol_table().try_emplace(protocol->name, protocol);
        ++g_stats.protocols;
    }
    const auto* classes = reinterpret_cast<Class const*>(image.classlist.address);
    const std::size_t class_count = image.classlist.size / sizeof(void*);
    for (std::size_t i = 0; i < class_count; ++i) {
        register_class(classes[i]);
        make_writable(classes[i], sizeof(ClassRec));
        make_writable(classes[i]->isa, sizeof(ClassRec));
    }
    for (std::size_t i = 0; i < class_count; ++i) pending_classes().push_back({image.header, classes[i]});
    g_stats.classes += class_count;
    const auto* categories = reinterpret_cast<Category* const*>(image.catlist.address);
    for (std::size_t i = 0; i < image.catlist.size / sizeof(void*); ++i) {
        pending_categories().push_back({image.header, categories[i]});
        ++g_stats.categories;
    }
    settle_pending();
    flush_caches();
}

void load_image(std::uintptr_t header) {
    std::vector<Class> classes;
    std::vector<Category*> categories;
    {
        const std::lock_guard guard(g_lock);
        const auto it = image_records().find(header);
        if (it == image_records().end()) return;
        classes = it->second.classes;
        categories = it->second.categories;
    }
    static const Sel load = sel_register("load");
    const auto call = [](Class cls, const MethodEntry* entry) {
        if (entry != nullptr) reinterpret_cast<void (*)(Class, Sel)>(entry->imp)(cls, entry->sel);
    };
    // Superclasses first, and only +load methods a class defines itself.
    std::set<Class> done;
    const auto load_class = [&](auto& self, Class cls) -> void {
        if (cls == nullptr || done.contains(cls)) return;
        if (std::find(classes.begin(), classes.end(), cls) == classes.end()) return;
        done.insert(cls);
        self(self, cls->superclass);
        // The class's own +load: a category's +load replaces it in the merged table.
        std::vector<MethodEntry> own;
        read_methods(ro_of(cls->isa)->base_methods, own);
        for (const MethodEntry& m : own) {
            if (m.sel == load) call(cls, &m);
        }
    };
    for (Class cls : classes) load_class(load_class, cls);
    for (const Category* category : categories) {
        std::vector<MethodEntry> methods;
        read_methods(category->class_methods, methods);
        for (const MethodEntry& m : methods) {
            if (m.sel == load) call(category->cls, &m);
        }
    }
}

namespace {

// +initialize runs superclass-first, once, on the first message to a class.
void initialize_class(Class cls) {
    static const Sel initialize = sel_register("initialize");
    if (cls == nullptr || !is_realized(cls)) return;
    ClassInfo* info = info_of(cls->isa);
    if (info->initialize_state.load() == 2) return;
    initialize_class(cls->superclass);
    thread_local const char t_thread_tag = 0;
    const auto self = reinterpret_cast<std::uint64_t>(&t_thread_tag);
    int expected = 0;
    if (!info->initialize_state.compare_exchange_strong(expected, 1)) {
        // Running elsewhere: wait for it. On the initializing thread, go on.
        while (info->initialize_state.load() == 1 && info->initializing_thread.load() != self)
            std::this_thread::yield();
        return;
    }
    info->initializing_thread.store(self);
    if (const MethodEntry* entry = class_find_method(cls->isa, initialize)) {
        reinterpret_cast<void (*)(Class, Sel)>(entry->imp)(cls, initialize);
    }
    info->initialize_state.store(2);
}

}  // namespace

extern "C" {
ClassRec* nc_objc_tagged_table[kTaggedTableSize] = {};
}

bool tagged_register(std::size_t index, Class cls) {
    if (index >= kTaggedTableSize || index == 7 || nc_objc_tagged_table[index] != nullptr) return false;
    nc_objc_tagged_table[index] = cls;
    return true;
}

Imp lookup_imp(Class cls, Sel sel, Id receiver, bool stret) {
    if (receiver != nullptr && class_is_meta(cls)) initialize_class(reinterpret_cast<Class>(receiver));
    if (const MethodEntry* entry = class_find_method(cls, sel)) {
        const ClassInfo* owner = class_is_meta(cls) ? info_of(cls) : info_of(cls->isa);
        if (owner->initialize_state.load(std::memory_order_acquire) != 1) {
            const std::lock_guard guard(g_lock);
            cache_insert(cls, sel, entry->imp);
        }
        return entry->imp;
    }
    static const Sel resolve_instance = sel_register("resolveInstanceMethod:");
    static const Sel resolve_class = sel_register("resolveClassMethod:");
    const bool meta = class_is_meta(cls);
    if (receiver != nullptr) {
        // The resolvers are class methods: send to the class itself.
        const Class target = meta ? reinterpret_cast<Class>(receiver) : cls;
        const Sel resolver = meta ? resolve_class : resolve_instance;
        if (const MethodEntry* entry = class_find_method(target->isa, resolver)) {
            const bool resolved = reinterpret_cast<bool (*)(Class, Sel, Sel)>(entry->imp)(target, resolver, sel);
            if (resolved) {
                if (const MethodEntry* found = class_find_method(cls, sel)) return found->imp;
            }
        }
    }
    return reinterpret_cast<Imp>(stret ? &nc_objc_msgForward_stret : &nc_objc_msgForward);
}

}  // namespace nightcap::darwin::objc
