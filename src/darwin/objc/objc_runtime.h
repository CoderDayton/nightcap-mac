// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace nightcap::darwin::objc {

struct Object;
struct ClassRec;
using Id = Object*;
using Class = ClassRec*;
using Sel = const char*;  // interned: equal selectors are equal pointers
using Imp = void (*)();

// Probed by the objc_msgSend stubs in msgsend.cc: do not reorder.
struct Bucket {
    Sel sel;
    Imp imp;
};
struct CacheTable {
    std::uint64_t mask_bytes;  // (bucket count - 1) * 16
    Bucket buckets[1];
};

constexpr std::uint32_t kRoMeta = 1;
constexpr std::uint32_t kRoRoot = 2;
constexpr std::uint32_t kRoHasCxxStructors = 4;
constexpr std::uint32_t kSmallMethodList = 0x80000000;
constexpr std::uint32_t kEntsizeMask = 0xfffc;
constexpr std::uintptr_t kRealizedBit = std::uintptr_t{1} << 63;
constexpr std::uintptr_t kPointerMask = 0x00007ffffffffff8;

struct Method {
    Sel name;
    const char* types;
    Imp imp;
};

struct MethodList {
    std::uint32_t entsize_and_flags;
    std::uint32_t count;
};

struct Ivar {
    std::int32_t* offset;
    const char* name;
    const char* type;
    std::uint32_t alignment_raw;
    std::uint32_t size;
};

struct IvarList {
    std::uint32_t entsize_and_flags;
    std::uint32_t count;
};

struct Property {
    const char* name;
    const char* attributes;
};

struct PropertyList {
    std::uint32_t entsize_and_flags;
    std::uint32_t count;
};

struct Protocol {
    Class isa;
    const char* name;
    struct ProtocolList* protocols;
    MethodList* instance_methods;
    MethodList* class_methods;
    MethodList* optional_instance_methods;
    MethodList* optional_class_methods;
    PropertyList* instance_properties;
    std::uint32_t size;
    std::uint32_t flags;
};

struct ProtocolList {
    std::uintptr_t count;
};

struct ClassRo {
    std::uint32_t flags;
    std::uint32_t instance_start;
    std::uint32_t instance_size;
    std::uint32_t reserved;
    const std::uint8_t* ivar_layout;
    const char* name;
    MethodList* base_methods;
    ProtocolList* base_protocols;
    IvarList* ivars;
    const std::uint8_t* weak_ivar_layout;
    PropertyList* base_properties;
};

struct Category {
    const char* name;
    Class cls;
    MethodList* instance_methods;
    MethodList* class_methods;
    ProtocolList* protocols;
    PropertyList* instance_properties;
};

struct MethodEntry {
    Sel sel;
    const char* types;
    Imp imp;
};

struct ClassInfo {
    Class cls = nullptr;
    const ClassRo* ro = nullptr;
    std::string name;
    std::unordered_map<Sel, MethodEntry> methods;  // own methods, categories applied
    std::vector<Protocol*> protocols;
    std::vector<Ivar*> ivars;
    std::vector<const Property*> properties;
    std::uint32_t instance_start = 0;
    std::uint32_t instance_size = 0;
    bool meta = false;
    bool constants = false;  // instances are static: retain and release do nothing
    bool has_cxx_structors = false;
    std::atomic<int> initialize_state{0};  // 0 no, 1 running, 2 done
    std::atomic<std::uint64_t> initializing_thread{0};
    std::atomic<std::int64_t> live{0};
};

// Laid out like the compiler's classes: five words.
struct ClassRec {
    Class isa;
    Class superclass;
    CacheTable* cache;
    void* reserved;
    std::uintptr_t bits;  // a ClassRo* until realized, then a ClassInfo* | kRealizedBit
};
static_assert(sizeof(ClassRec) == 40);

struct Object {
    Class isa;
};

struct Super {
    Id receiver;
    Class super_class;
};

inline bool is_realized(const ClassRec* cls) { return (cls->bits & kRealizedBit) != 0; }
inline ClassInfo* info_of(const ClassRec* cls) { return reinterpret_cast<ClassInfo*>(cls->bits & ~kRealizedBit); }
inline const ClassRo* ro_of(const ClassRec* cls) {
    return is_realized(cls) ? info_of(cls)->ro : reinterpret_cast<const ClassRo*>(cls->bits & kPointerMask);
}
// Tagged pointers: bit 0 set. Bits 1-3 pick one of seven classes; 7 means the
// extended tag in bits 4-11. The msgSend stubs read the same table.
constexpr std::size_t kTaggedTableSize = 8 + 256;
extern "C" ClassRec* nc_objc_tagged_table[kTaggedTableSize] __attribute__((visibility("hidden")));

inline bool is_tagged(const void* object) { return (reinterpret_cast<std::uintptr_t>(object) & 1) != 0; }
inline std::size_t tagged_index(const void* object) {
    const auto bits = reinterpret_cast<std::uintptr_t>(object);
    const std::size_t tag = (bits >> 1) & 7;
    return tag == 7 ? 8 + ((bits >> 4) & 0xff) : tag;
}
// 60 payload bits for tags 0-6, 52 for extended tags (index 8 + n).
inline Id tagged_make(std::size_t index, std::uint64_t payload) {
    const std::uintptr_t bits =
        index < 7 ? (payload << 4) | (index << 1) | 1 : (payload << 12) | ((index - 8) << 4) | (7 << 1) | 1;
    return reinterpret_cast<Id>(bits);
}
inline std::uint64_t tagged_payload(const void* object) {
    const auto bits = reinterpret_cast<std::uintptr_t>(object);
    return tagged_index(object) < 7 ? bits >> 4 : bits >> 12;
}
bool tagged_register(std::size_t index, Class cls);

inline Class class_of(Id object) {
    if (is_tagged(object)) return nc_objc_tagged_table[tagged_index(object)];
    return reinterpret_cast<Class>(reinterpret_cast<std::uintptr_t>(object->isa) & kPointerMask);
}

Sel sel_register(const char* name);

Class class_named(const char* name);
bool class_is_known(const void* candidate);
Class class_super(Class cls);
const char* class_name_of(Class cls);
bool class_is_meta(Class cls);
bool class_inherits(Class cls, Class ancestor);
Class class_allocate_pair(Class superclass, const char* name, std::size_t extra);
void class_register_pair(Class cls);
bool class_add_method(Class cls, Sel sel, Imp imp, const char* types);
// Both return the replaced implementation; a method new to cls returns null.
Imp class_replace_method(Class cls, Sel sel, Imp imp, const char* types);
Imp method_set_imp(const MethodEntry* method, Imp imp);
bool class_add_ivar(Class cls, const char* name, std::size_t size, std::uint8_t alignment, const char* types);
bool class_conforms(Class cls, const Protocol* protocol);
bool protocol_conforms(const Protocol* protocol, const Protocol* other);
std::size_t class_instance_size(Class cls);
const MethodEntry* class_find_method(Class cls, Sel sel);
Ivar* class_find_ivar(Class cls, const char* name);

// Looks sel up through cls and its superclasses, initializing the class
// first and falling back to resolution and forwarding. Never null: a miss
// returns the forwarding trampoline.
Imp lookup_imp(Class cls, Sel sel, Id receiver = nullptr, bool stret = false);
// The same, with no side effects: null when no class in the chain has it.
Imp find_imp(Class cls, Sel sel);
Imp cached_imp(Class cls, Sel sel);
void flush_caches();

Id instance_create(Class cls, std::size_t extra = 0);
void instance_dispose(Id object);
std::vector<std::pair<std::string, std::int64_t>> live_instances();
Id retain(Id object);
void release(Id object);
Id autorelease(Id object);
Id autorelease(Id object, const void* site);
Id take_autoreleased(Id object);
std::uint32_t retain_count(Id object);

template <typename R = Id, typename... Args>
R send(Id receiver, Sel sel, Args... args) {
    using Fn = R (*)(Id, Sel, Args...);
    if (receiver == nullptr) {
        if constexpr (std::is_void_v<R>) {
            return;
        } else {
            return R{};
        }
    }
    const Class cls = class_of(receiver);
    Imp imp = cached_imp(cls, sel);
    if (imp == nullptr) imp = lookup_imp(cls, sel, receiver);
    return reinterpret_cast<Fn>(imp)(receiver, sel, args...);
}

struct ImageSections {
    std::uintptr_t header = 0;
    struct Range {
        std::uintptr_t address = 0;
        std::size_t size = 0;
    };
    Range selrefs, classlist, catlist, protolist;
};
struct MapStats {
    std::size_t classes = 0, realized = 0, categories = 0, attached = 0, protocols = 0;
    std::vector<std::string> unrealized;
};
MapStats map_stats();
void map_image(const ImageSections& image);
void load_image(std::uintptr_t header);

extern ClassRec g_nsobject_class;
extern ClassRec g_nsobject_meta;
void register_root_class();

void class_bootstrap(Class cls);
Id weak_store(Id* location, Id object);
Id weak_load_retained(Id* location);
void association_set(Id object, const void* key, Id value, std::uintptr_t policy);
Id association_get(Id object, const void* key);
void clear_weak_references(Id object);
void remove_associations(Id object);
void* pool_push();
void pool_pop(void* token);
void* client_pool_push();
void client_pool_pop(void* token);
Id autorelease_return(Id object, const void* return_address);
std::vector<std::pair<const void*, std::uint64_t>> pooled_returns(std::size_t top);
struct OutsidePool {
    std::string thread;
    const void* site;
    std::string cls;
    std::uint64_t count;
};
std::vector<OutsidePool> outside_pool_sites(std::size_t top);
Id claim_owned(Id object);
Id claim_unowned(Id object);
struct PoolActivity {
    std::string thread;
    std::size_t pending = 0;
    std::uint64_t outside = 0;
    std::uint64_t client_pushes = 0;
    std::uint64_t client_pops = 0;
    std::uint64_t our_pushes = 0;
    std::uint64_t our_pops = 0;
};
std::vector<PoolActivity> pool_activity();

[[noreturn]] void fatal(const char* format, ...) __attribute__((format(printf, 1, 2)));

extern "C" Imp nc_objc_lookup_slow(Class cls, Sel sel, Id receiver, int stret);

}  // namespace nightcap::darwin::objc
