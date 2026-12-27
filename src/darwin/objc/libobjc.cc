// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/libobjc.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "nightcap/darwin/dispatch.h"
#include "objc_runtime.h"
#include "registry.h"

extern "C" {
void nc_objc_msgSend();
void nc_objc_msgSend_stret();
void nc_objc_msgSendSuper2();
void nc_objc_msgSendSuper2_stret();
}

namespace nightcap::darwin {
namespace {

using namespace objc;

// libc++abi's entry points, from the Mach-O libc++ once it is loaded.
struct CxxAbi {
    void* (*begin_catch)(void*) = nullptr;
    void (*end_catch)() = nullptr;
    void* (*allocate)(std::size_t) = nullptr;
    void (*throw_exception)(void*, const void*, void (*)(void*)) = nullptr;
    void (*rethrow)() = nullptr;
    const void* (*current_type)() = nullptr;
    int (*personality)(int, int, std::uint64_t, void*, void*) = nullptr;
};
CxxAbi g_cxx;

alignas(16) CacheTable g_empty_cache_symbol{};
struct EhType;
extern EhType g_ehtype_id;

[[noreturn]] void missing_abi() { fatal("the Mach-O libc++ is not loaded: exceptions are unavailable"); }

// ARC.

Id objc_retain(Id object) { return retain(object); }
void objc_release(Id object) { release(object); }
Id objc_autorelease(Id object) { return autorelease(object, __builtin_return_address(0)); }
Id objc_retain_autorelease(Id object) { return autorelease(retain(object), __builtin_return_address(0)); }
Id objc_autorelease_return(Id object) { return autorelease_return(object, __builtin_return_address(0)); }
Id objc_retain_autorelease_return(Id object) { return autorelease_return(retain(object), __builtin_return_address(0)); }
void* objc_retain_block(void* block) { return block_copy(block); }

Id objc_alloc(Class cls) {
    static const Sel alloc = sel_register("alloc");
    return send(reinterpret_cast<Id>(cls), alloc);
}

void objc_store_strong(Id* location, Id object) {
    Id previous = *location;
    if (previous == object) return;
    retain(object);
    *location = object;
    release(previous);
}

Id objc_init_weak(Id* location, Id object) {
    *location = nullptr;
    return weak_store(location, object);
}
Id objc_store_weak(Id* location, Id object) { return weak_store(location, object); }
void objc_destroy_weak(Id* location) { weak_store(location, nullptr); }
Id objc_load_weak_retained(Id* location) { return weak_load_retained(location); }
void objc_copy_weak(Id* to, Id* from) {
    Id object = weak_load_retained(from);
    *to = nullptr;
    weak_store(to, object);
    release(object);
}
void objc_move_weak(Id* to, Id* from) {
    Id object = weak_load_retained(from);
    *to = nullptr;
    weak_store(to, object);
    weak_store(from, nullptr);
    release(object);
}

void* pool_push_export() { return client_pool_push(); }
void pool_pop_export(void* token) { client_pool_pop(token); }

// Properties.

std::mutex g_property_lock;

Id objc_get_property(Id self, Sel, std::ptrdiff_t offset, bool atomic) {
    Id* slot = reinterpret_cast<Id*>(reinterpret_cast<char*>(self) + offset);
    if (!atomic) return *slot;
    const std::lock_guard guard(g_property_lock);
    return autorelease_return(retain(*slot), __builtin_return_address(0));
}

void set_property(Id self, std::ptrdiff_t offset, Id value, bool atomic, bool copy) {
    static const Sel copy_sel = sel_register("copyWithZone:");
    Id* slot = reinterpret_cast<Id*>(reinterpret_cast<char*>(self) + offset);
    Id fresh = copy ? send(value, copy_sel, static_cast<void*>(nullptr)) : retain(value);
    Id previous;
    {
        std::unique_lock guard(g_property_lock, std::defer_lock);
        if (atomic) guard.lock();
        previous = *slot;
        *slot = fresh;
    }
    release(previous);
}

void objc_set_property_atomic(Id self, Sel, Id value, std::ptrdiff_t offset) {
    set_property(self, offset, value, true, false);
}
void objc_set_property_atomic_copy(Id self, Sel, Id value, std::ptrdiff_t offset) {
    set_property(self, offset, value, true, true);
}
void objc_set_property_nonatomic_copy(Id self, Sel, Id value, std::ptrdiff_t offset) {
    set_property(self, offset, value, false, true);
}
void objc_set_property_nonatomic(Id self, Sel, Id value, std::ptrdiff_t offset) {
    set_property(self, offset, value, false, false);
}

// @synchronized.

struct SyncEntry {
    std::recursive_mutex mutex;
    int users = 0;
};
std::mutex g_sync_lock;
std::map<const void*, std::shared_ptr<SyncEntry>> g_sync;

int objc_sync_enter(Id object) {
    if (object == nullptr) return 0;
    std::shared_ptr<SyncEntry> entry;
    {
        const std::lock_guard guard(g_sync_lock);
        auto& slot = g_sync[object];
        if (!slot) slot = std::make_shared<SyncEntry>();
        ++slot->users;
        entry = slot;
    }
    entry->mutex.lock();
    return 0;
}

int objc_sync_exit(Id object) {
    if (object == nullptr) return 0;
    const std::lock_guard guard(g_sync_lock);
    const auto it = g_sync.find(object);
    if (it == g_sync.end()) return -1;
    it->second->mutex.unlock();
    if (--it->second->users == 0) g_sync.erase(it);
    return 0;
}

// Associated objects. Policies: 0 assign, 1 retain, 3 copy (the atomic forms add 0x300).

void objc_set_associated_object(Id object, const void* key, Id value, std::uintptr_t policy) {
    static const Sel copy_sel = sel_register("copy");
    if (object == nullptr) return;
    if ((policy & 3) == 3 && value != nullptr) {
        value = send(value, copy_sel);
        association_set(object, key, value, policy);
        release(value);
        return;
    }
    association_set(object, key, value, policy);
}
Id objc_get_associated_object(Id object, const void* key) {
    return object == nullptr ? nullptr : association_get(object, key);
}

// Exceptions: Nightcap's C++ ABI is the Mach-O libc++, so ObjC's entry
// points forward to it.

void* objc_begin_catch(void* exception) {
    if (g_cxx.begin_catch == nullptr) missing_abi();
    void* object = g_cxx.begin_catch(exception);
    // ObjC exceptions are stored as an id; the handler wants the object.
    if (g_cxx.current_type != nullptr && g_cxx.current_type() == &g_ehtype_id) return *static_cast<Id*>(object);
    return object;
}
void objc_end_catch() {
    if (g_cxx.end_catch == nullptr) missing_abi();
    g_cxx.end_catch();
}
int objc_personality(int version, int actions, std::uint64_t exception_class, void* exception, void* context) {
    if (g_cxx.personality == nullptr) missing_abi();
    return g_cxx.personality(version, actions, exception_class, exception, context);
}

struct EhType {
    void* vtable;
    const char* name;
    void* cls;  // for @catch(Foo *): the class; null for id
};

void catch_noop() {}
// The vtable's type_info: a class with no bases, made a libc++ __class_type_info once libc++ loads. libc++abi
// dynamic_casts a thrown type to test it against a C++ class handler, and a null type_info faults there.
struct {
    const void* vtable;
    const char* name;
} g_ehtype_class{nullptr, "N9nightcap11objc_ehtypeE"};
bool catch_can_catch(const EhType* catch_type, const void* thrown_type, void** adjusted);
void* g_ehtype_vtable[16] = {
    nullptr,
    nullptr,
    reinterpret_cast<void*>(&catch_noop),
    reinterpret_cast<void*>(&catch_noop),
    reinterpret_cast<void*>(&catch_noop),
    reinterpret_cast<void*>(&catch_noop),
    reinterpret_cast<void*>(&catch_can_catch),
    reinterpret_cast<void*>(&catch_noop),
    reinterpret_cast<void*>(&catch_noop),
    reinterpret_cast<void*>(&catch_noop)};
EhType g_ehtype_id{&g_ehtype_vtable[2], "@id", nullptr};

bool is_objc_ehtype(const void* type) {
    return type != nullptr && static_cast<void* const*>(type)[0] == &g_ehtype_vtable[2];
}

// libc++abi asks a handler's type whether it takes the thrown one. ObjC
// handlers take only exceptions thrown by objc_exception_throw.
bool catch_can_catch(const EhType* catch_type, const void* thrown_type, void** adjusted) {
    if (!is_objc_ehtype(thrown_type)) return false;
    if (catch_type->cls == nullptr) return true;
    Class cls = reinterpret_cast<Class>(catch_type->cls);
    Id* thrown = static_cast<Id*>(*adjusted);
    return class_is_known(cls) && thrown != nullptr && *thrown != nullptr && class_inherits(class_of(*thrown), cls);
}

[[noreturn]] void objc_exception_throw(Id exception) {
    if (g_cxx.allocate == nullptr || g_cxx.throw_exception == nullptr) missing_abi();
    Id* slot = static_cast<Id*>(g_cxx.allocate(sizeof(Id)));
    *slot = exception;
    g_cxx.throw_exception(slot, &g_ehtype_id, nullptr);
    __builtin_unreachable();
}

// Raises NSGenericException once Foundation is present.
[[noreturn]] void objc_enumeration_mutation(Id) {
    const Class exception = class_named("NSException");
    const Class string = class_named("NSString");
    if (exception == nullptr || string == nullptr) fatal("collection mutated while being enumerated");
    const auto text = [&](const char* value) {
        return send<Id>(reinterpret_cast<Id>(string), sel_register("stringWithUTF8String:"), value);
    };
    objc_exception_throw(send<Id>(reinterpret_cast<Id>(exception), sel_register("exceptionWithName:reason:userInfo:"),
                                  text("NSGenericException"), text("collection was mutated while being enumerated"),
                                  static_cast<Id>(nullptr)));
}

[[noreturn]] void objc_exception_rethrow() {
    if (g_cxx.rethrow == nullptr) missing_abi();
    g_cxx.rethrow();
    __builtin_unreachable();
}

// The runtime's public C API, for Mach-O code that asks for classes by name.

Class objc_get_class(const char* name) { return name != nullptr ? class_named(name) : nullptr; }
Sel sel_register_name(const char* name) { return sel_register(name); }
const char* sel_get_name(Sel sel) { return sel; }
Class object_get_class(Id object) { return object == nullptr ? nullptr : class_of(object); }
const char* class_get_name(Class cls) { return cls == nullptr ? "nil" : class_name_of(cls); }
signed char class_is_meta_class(Class cls) { return cls != nullptr && class_is_meta(cls) ? 1 : 0; }
Class class_get_superclass(Class cls) { return cls == nullptr ? nullptr : cls->superclass; }
// objc4 refuses a nil class or ivar in these.
Id class_create_instance(Class cls, std::size_t extra) {
    return cls != nullptr ? instance_create(cls, extra) : nullptr;
}
Class objc_allocate_class_pair(Class super, const char* name, std::size_t extra) {
    return class_allocate_pair(super, name, extra);
}
void objc_register_class_pair(Class cls) { class_register_pair(cls); }
bool class_add_method_export(Class cls, Sel sel, Imp imp, const char* types) {
    return cls != nullptr && class_add_method(cls, sel, imp, types);
}
bool class_add_ivar_export(Class cls, const char* name, std::size_t size, std::uint8_t alignment, const char* types) {
    return cls != nullptr && class_add_ivar(cls, name, size, alignment, types);
}
Imp class_get_method_implementation(Class cls, Sel sel) {
    return cls != nullptr && sel != nullptr ? lookup_imp(cls, sel) : nullptr;
}
const MethodEntry* class_get_instance_method(Class cls, Sel sel) {
    return cls != nullptr && sel != nullptr ? class_find_method(cls, sel) : nullptr;
}
Imp class_replace_method_export(Class cls, Sel sel, Imp imp, const char* types) {
    return cls != nullptr && sel != nullptr ? class_replace_method(cls, sel, imp, types) : nullptr;
}
Imp method_get_implementation(const MethodEntry* method) { return method != nullptr ? method->imp : nullptr; }
const char* method_get_type_encoding(const MethodEntry* method) { return method != nullptr ? method->types : nullptr; }
Imp method_set_implementation(const MethodEntry* method, Imp imp) {
    return method != nullptr && imp != nullptr ? method_set_imp(method, imp) : nullptr;
}
const char* object_get_class_name(Id object) { return object == nullptr ? "nil" : class_name_of(class_of(object)); }
Ivar* class_get_instance_variable(Class cls, const char* name) {
    return cls != nullptr && name != nullptr ? class_find_ivar(cls, name) : nullptr;
}
std::ptrdiff_t ivar_get_offset(Ivar* ivar) { return ivar != nullptr ? *ivar->offset : 0; }

}  // namespace

namespace objc {
void exception_throw(Id exception) { objc_exception_throw(exception); }

// The typeinfo behind a compiler's @catch(Cls *) clause; OBJC_EHTYPE_$_Cls points at one.
void* make_ehtype(Class cls) { return new EhType{&g_ehtype_vtable[2], class_name_of(cls), cls}; }
}

loader::HostLibrary make_libobjc() {
    register_root_class();
    set_block_object_hooks([](const void* object) { retain(const_cast<Id>(static_cast<const Object*>(object))); },
                           [](const void* object) { release(const_cast<Id>(static_cast<const Object*>(object))); });
    loader::HostLibrary library{std::string(kLibObjcInstallName)};
    define(library, "_objc_msgSend", &nc_objc_msgSend);
    define(library, "_objc_msgSend_stret", &nc_objc_msgSend_stret);
    define(library, "_objc_msgSendSuper2", &nc_objc_msgSendSuper2);
    define(library, "_objc_msgSendSuper2_stret", &nc_objc_msgSendSuper2_stret);
    define(library, "_objc_retain", &objc_retain);
    define(library, "_objc_release", &objc_release);
    define(library, "_objc_autorelease", &objc_autorelease);
    define(library, "_objc_retainAutorelease", &objc_retain_autorelease);
    define(library, "_objc_autoreleaseReturnValue", &objc_autorelease_return);
    define(library, "_objc_retainAutoreleaseReturnValue", &objc_retain_autorelease_return);
    define(library, "_objc_retainAutoreleasedReturnValue", &claim_owned);
    define(library, "_objc_unsafeClaimAutoreleasedReturnValue", &claim_unowned);
    define(library, "_objc_retainBlock", &objc_retain_block);
    define(library, "_objc_alloc", &objc_alloc);
    define(library, "_objc_storeStrong", &objc_store_strong);
    define(library, "_objc_initWeak", &objc_init_weak);
    define(library, "_objc_storeWeak", &objc_store_weak);
    define(library, "_objc_destroyWeak", &objc_destroy_weak);
    define(library, "_objc_loadWeakRetained", &objc_load_weak_retained);
    define(library, "_objc_copyWeak", &objc_copy_weak);
    define(library, "_objc_moveWeak", &objc_move_weak);
    define(library, "_objc_autoreleasePoolPush", &pool_push_export);
    define(library, "_objc_autoreleasePoolPop", &pool_pop_export);
    define(library, "_objc_getProperty", &objc_get_property);
    define(library, "_objc_setProperty_atomic", &objc_set_property_atomic);
    define(library, "_objc_setProperty_atomic_copy", &objc_set_property_atomic_copy);
    define(library, "_objc_setProperty_nonatomic_copy", &objc_set_property_nonatomic_copy);
    define(library, "_objc_setProperty_nonatomic", &objc_set_property_nonatomic);
    define(library, "_objc_sync_enter", &objc_sync_enter);
    define(library, "_objc_sync_exit", &objc_sync_exit);
    define(library, "_objc_enumerationMutation", &objc_enumeration_mutation);
    define(library, "_objc_setAssociatedObject", &objc_set_associated_object);
    define(library, "_objc_getAssociatedObject", &objc_get_associated_object);
    define(library, "_objc_begin_catch", &objc_begin_catch);
    define(library, "_objc_end_catch", &objc_end_catch);
    define(library, "_objc_exception_throw", &objc_exception_throw);
    define(library, "_objc_exception_rethrow", &objc_exception_rethrow);
    define(library, "___objc_personality_v0", &objc_personality);
    define(library, "_objc_ehtype_vtable", &g_ehtype_vtable);
    define(library, "_OBJC_EHTYPE_id", &g_ehtype_id);
    define(library, "__objc_empty_cache", &g_empty_cache_symbol);
    define(library, "_OBJC_CLASS_$_NSObject", &g_nsobject_class);
    define(library, "_OBJC_METACLASS_$_NSObject", &g_nsobject_meta);
    define(library, "_objc_getClass", &objc_get_class);
    define(library, "_objc_lookUpClass", &objc_get_class);
    define(library, "_sel_registerName", &sel_register_name);
    define(library, "_sel_getName", &sel_get_name);
    define(library, "_object_getClass", &object_get_class);
    define(library, "_class_getName", &class_get_name);
    define(library, "_class_isMetaClass", &class_is_meta_class);
    define(library, "_class_getSuperclass", &class_get_superclass);
    define(library, "_class_createInstance", &class_create_instance);
    define(library, "_objc_allocateClassPair", &objc_allocate_class_pair);
    define(library, "_objc_registerClassPair", &objc_register_class_pair);
    define(library, "_class_addMethod", &class_add_method_export);
    define(library, "_class_addIvar", &class_add_ivar_export);
    define(library, "_class_getMethodImplementation", &class_get_method_implementation);
    define(library, "_class_getInstanceVariable", &class_get_instance_variable);
    define(library, "_class_getInstanceMethod", &class_get_instance_method);
    define(library, "_class_replaceMethod", &class_replace_method_export);
    define(library, "_method_getImplementation", &method_get_implementation);
    define(library, "_method_getTypeEncoding", &method_get_type_encoding);
    define(library, "_method_setImplementation", &method_set_implementation);
    define(library, "_object_getClassName", &object_get_class_name);
    define(library, "_ivar_getOffset", &ivar_get_offset);
    return library;
}

namespace {

void map_images(loader::Linker& linker, std::span<const loader::ImageInfo> images) {
    {
        const auto cxx = [&](const char* name) { return linker.find_symbol_in("/usr/lib/libc++.1.dylib", name); };
        if (const auto address = cxx("___cxa_begin_catch"))
            g_cxx.begin_catch = reinterpret_cast<void* (*)(void*)>(*address);
        if (const auto address = cxx("___cxa_end_catch")) g_cxx.end_catch = reinterpret_cast<void (*)()>(*address);
        if (const auto address = cxx("___cxa_allocate_exception"))
            g_cxx.allocate = reinterpret_cast<void* (*)(std::size_t)>(*address);
        if (const auto address = cxx("___cxa_throw")) {
            g_cxx.throw_exception = reinterpret_cast<void (*)(void*, const void*, void (*)(void*))>(*address);
        }
        if (const auto address = cxx("___cxa_rethrow")) g_cxx.rethrow = reinterpret_cast<void (*)()>(*address);
        if (const auto address = cxx("___cxa_current_exception_type")) {
            g_cxx.current_type = reinterpret_cast<const void* (*)()>(*address);
        }
        if (const auto address = cxx("___gxx_personality_v0")) {
            g_cxx.personality = reinterpret_cast<int (*)(int, int, std::uint64_t, void*, void*)>(*address);
        }
        if (const auto address = cxx("__ZTVN10__cxxabiv117__class_type_infoE");
            address && g_ehtype_vtable[1] == nullptr) {
            g_ehtype_class.vtable = reinterpret_cast<void* const*>(*address) + 2;
            g_ehtype_vtable[1] = &g_ehtype_class;
        }
        const auto section = [&](std::uintptr_t header, const char* name) {
            for (const char* segment : {"__DATA", "__DATA_CONST", "__DATA_DIRTY"}) {
                if (const auto found = linker.find_section(header, segment, name))
                    return ImageSections::Range{found->address, found->size};
            }
            return ImageSections::Range{};
        };
        // Dependencies sit after their dependents in load order: map them first.
        for (auto it = images.rbegin(); it != images.rend(); ++it) {
            ImageSections sections;
            sections.header = it->header_address;
            sections.selrefs = section(it->header_address, "__objc_selrefs");
            sections.classlist = section(it->header_address, "__objc_classlist");
            sections.catlist = section(it->header_address, "__objc_catlist");
            sections.protolist = section(it->header_address, "__objc_protolist");
            map_image(sections);
        }
    }
}

}  // namespace

ObjcMapReport map_objc_images(loader::Linker& linker) {
    const std::vector<loader::ImageInfo> images = linker.images();
    map_images(linker, images);
    const MapStats stats = map_stats();
    return {stats.classes, stats.realized, stats.categories, stats.attached, stats.protocols, stats.unrealized};
}

void attach_objc(loader::Linker& linker) {
    loader::ImageObserver observer;
    observer.mapped = [&linker](std::span<const loader::ImageInfo> images) { map_images(linker, images); };
    observer.initializing = [](const loader::ImageInfo& image) { load_image(image.header_address); };
    linker.set_image_observer(std::move(observer));
}

}  // namespace nightcap::darwin
