// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Foundation's core: the class builder, NSObject's Foundation methods,
// NSException, autorelease pools, locks, NSMethodSignature and NSInvocation.

#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <memory>
#include <mutex>

#include "objc/objc_call.h"
#include "fnd.h"

namespace nightcap::darwin::objc {
[[noreturn]] void exception_throw(Id exception);
}

namespace nightcap::darwin::fnd {

Classes g_classes{};

const char* intern_types(std::string types) {
    static std::deque<std::string> storage;
    static std::mutex lock;
    const std::lock_guard guard(lock);
    storage.push_back(std::move(types));
    return storage.back().c_str();
}

Builder::Builder(const char* name, Class super) : cls_(objc::class_allocate_pair(super, name, 0)) {
    if (cls_ == nullptr) objc::fatal("Foundation class %s is already defined", name);
}

Builder& Builder::ivar(const char* name, std::size_t size) {
    objc::class_add_ivar(cls_, name, size, 3, "^v");
    return *this;
}

Class Builder::finish() {
    objc::class_register_pair(cls_);
    return cls_;
}

Id make_instance(Class cls) { return objc::instance_create(cls); }

void raise(const char* name, const char* format, ...) {
    char reason[512];
    std::va_list args;
    va_start(args, format);
    std::vsnprintf(reason, sizeof reason, format, args);
    va_end(args);
    Id exception = cmsg(g_classes.exception, "exceptionWithName:reason:userInfo:", string_utf8(name),
                        string_utf8(reason), static_cast<Id>(nullptr));
    objc::exception_throw(exception);
}

namespace {

Id nsobject_description(Id self, Sel) {
    char text[160];
    std::snprintf(text, sizeof text, "<%s: %p>", objc::class_name_of(objc::class_of(self)), static_cast<void*>(self));
    return string_utf8(text);
}
Id class_description(Class self, Sel) { return string_utf8(objc::class_name_of(self)); }
Id nsobject_class_name(Id self, Sel) { return string_utf8(objc::class_name_of(objc::class_of(self))); }
Id nsobject_forwarding_target(Id, Sel, Sel) { return nullptr; }
Class nsobject_superclass_instance(Id self, Sel) { return objc::class_of(self)->superclass; }
Imp nsobject_method_for(Id self, Sel, Sel sel) { return objc::lookup_imp(objc::class_of(self), sel); }
Imp class_method_for(Class self, Sel, Sel sel) { return objc::lookup_imp(self->isa, sel); }

Id signature_for_types(const char* types) {
    Id signature = cmsg(g_classes.signature, "signatureWithObjCTypes:", types);
    return signature;
}
Id nsobject_method_signature(Id self, Sel, Sel sel) {
    const objc::MethodEntry* entry = objc::class_find_method(objc::class_of(self), sel);
    return entry != nullptr && entry->types != nullptr ? signature_for_types(entry->types) : nullptr;
}
Id class_instance_signature(Class self, Sel, Sel sel) {
    const objc::MethodEntry* entry = objc::class_find_method(self, sel);
    return entry != nullptr && entry->types != nullptr ? signature_for_types(entry->types) : nullptr;
}
Id class_method_signature(Class self, Sel, Sel sel) {
    const objc::MethodEntry* entry = objc::class_find_method(self->isa, sel);
    return entry != nullptr && entry->types != nullptr ? signature_for_types(entry->types) : nullptr;
}
void nsobject_forward_invocation(Id self, Sel, Id invocation) {
    msg<void>(self, "doesNotRecognizeSelector:", msg<Sel>(invocation, "selector"));
}

void define_nsobject() {
    Class root = &objc::g_nsobject_class;
    Class meta = root->isa;
    const auto add = [](Class cls, const char* name, auto fn, const char* types) {
        objc::class_add_method(cls, objc::sel_register(name), reinterpret_cast<Imp>(fn), types);
    };
    add(root, "description", nsobject_description, "@16@0:8");
    add(root, "debugDescription", nsobject_description, "@16@0:8");
    add(root, "className", nsobject_class_name, "@16@0:8");
    add(root, "superclass", nsobject_superclass_instance, "#16@0:8");
    add(root, "forwardingTargetForSelector:", nsobject_forwarding_target, "@24@0:8:16");
    add(root, "methodSignatureForSelector:", nsobject_method_signature, "@24@0:8:16");
    add(root, "forwardInvocation:", nsobject_forward_invocation, "v24@0:8@16");
    add(root, "methodForSelector:", nsobject_method_for, "^?24@0:8:16");
    add(meta, "description", class_description, "@16@0:8");
    add(meta, "debugDescription", class_description, "@16@0:8");
    add(meta, "forwardingTargetForSelector:", nsobject_forwarding_target, "@24@0:8:16");
    add(meta, "instanceMethodSignatureForSelector:", class_instance_signature, "@24@0:8:16");
    add(meta, "methodSignatureForSelector:", class_method_signature, "@24@0:8:16");
    add(meta, "instanceMethodForSelector:", class_method_for, "^?24@0:8:16");
}

// NSException.

struct ExceptionState {
    Id name = nullptr, reason = nullptr, user_info = nullptr;
};

Id exception_init(Id self, Sel, Id name, Id reason, Id info) {
    auto* s = new ExceptionState;
    s->name = objc::retain(name);
    s->reason = objc::retain(reason);
    s->user_info = objc::retain(info);
    state_slot(self) = s;
    return self;
}
Id exception_make(Class cls, Sel, Id name, Id reason, Id info) {
    return keep(exception_init(make_instance(cls), nullptr, name, reason, info));
}
Id exception_name(Id self, Sel) { return state<ExceptionState>(self)->name; }
Id exception_reason(Id self, Sel) { return state<ExceptionState>(self)->reason; }
Id exception_user_info(Id self, Sel) { return state<ExceptionState>(self)->user_info; }
void exception_dealloc(Id self, Sel) {
    if (auto* s = state<ExceptionState>(self)) {
        objc::release(s->name);
        objc::release(s->reason);
        objc::release(s->user_info);
        delete s;
    }
    objc::instance_dispose(self);
}
void exception_raise(Id self, Sel) { objc::exception_throw(self); }
Id exception_description(Id self, Sel) {
    const auto* s = state<ExceptionState>(self);
    return string_utf8(utf8_of(s->name) + ": " + utf8_of(s->reason));
}
Id exception_copy(Id self, Sel, void*) { return objc::retain(self); }
Id exception_stack(Id, Sel) { return array_from({}); }

// NSAutoreleasePool: the state slot holds the runtime's pool token.

Id pool_init(Id self, Sel) {
    state_slot(self) = objc::client_pool_push();
    return self;
}
void pool_drain(Id self, Sel) {
    if (void* token = state_slot(self)) {
        state_slot(self) = nullptr;
        objc::client_pool_pop(token);
    }
}
void pool_release(Id self, Sel) {
    pool_drain(self, nullptr);
    objc::instance_dispose(self);
}
Id pool_retain(Id self, Sel) { return self; }

struct PlainLock {
    std::timed_mutex mutex;
    Id name = nullptr;
};
struct RecursiveLock {
    std::recursive_timed_mutex mutex;
    Id name = nullptr;
};
struct Condition {
    std::mutex mutex;
    std::condition_variable cv;
    Id name = nullptr;
};

template <typename T>
Id lock_init(Id self, Sel) {
    state_slot(self) = new T;
    return self;
}
template <typename T>
void lock_dealloc(Id self, Sel) {
    if (auto* lock = state<T>(self)) {
        objc::release(lock->name);
        delete lock;
    }
    objc::instance_dispose(self);
}
template <typename T>
void lock_lock(Id self, Sel) {
    state<T>(self)->mutex.lock();
}
template <typename T>
void lock_unlock(Id self, Sel) {
    state<T>(self)->mutex.unlock();
}
template <typename T>
bool lock_try(Id self, Sel) {
    return state<T>(self)->mutex.try_lock();
}
template <typename T>
bool lock_before(Id self, Sel, Id date) {
    const double seconds = msg<double>(date, "timeIntervalSinceNow");
    const auto limit =
        std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                                               std::chrono::duration<double>(seconds > 0 ? seconds : 0));
    return state<T>(self)->mutex.try_lock_until(limit);
}
template <typename T>
Id lock_get_name(Id self, Sel) {
    return state<T>(self)->name;
}
template <typename T>
void lock_set_name(Id self, Sel, Id name) {
    T* lock = state<T>(self);
    Id copy = msg(name, "copy");
    objc::release(lock->name);
    lock->name = copy;
}

template <typename T>
Class define_lock(const char* name) {
    return Builder(name, &objc::g_nsobject_class)
        .ivar("_impl")
        .method("init", lock_init<T>)
        .method("dealloc", lock_dealloc<T>)
        .method("lock", lock_lock<T>)
        .method("unlock", lock_unlock<T>)
        .method("tryLock", lock_try<T>)
        .method("lockBeforeDate:", lock_before<T>)
        .method("name", lock_get_name<T>)
        .method("setName:", lock_set_name<T>)
        .finish();
}

void condition_lock(Id self, Sel) { state<Condition>(self)->mutex.lock(); }
void condition_unlock(Id self, Sel) { state<Condition>(self)->mutex.unlock(); }
bool condition_try(Id self, Sel) { return state<Condition>(self)->mutex.try_lock(); }
void condition_wait(Id self, Sel) {
    Condition* c = state<Condition>(self);
    std::unique_lock guard(c->mutex, std::adopt_lock);
    c->cv.wait(guard);
    guard.release();
}
bool condition_wait_until(Id self, Sel, Id date) {
    Condition* c = state<Condition>(self);
    const double seconds = msg<double>(date, "timeIntervalSinceNow");
    std::unique_lock guard(c->mutex, std::adopt_lock);
    const bool signalled =
        c->cv.wait_for(guard, std::chrono::duration<double>(seconds > 0 ? seconds : 0)) == std::cv_status::no_timeout;
    guard.release();
    return signalled;
}
void condition_signal(Id self, Sel) { state<Condition>(self)->cv.notify_one(); }
void condition_broadcast(Id self, Sel) { state<Condition>(self)->cv.notify_all(); }

// NSMethodSignature.

struct SignatureState {
    std::string types;
    objc::Signature layout;
};

Id signature_make(Class cls, Sel, const char* types) {
    auto signature = std::make_unique<SignatureState>();
    signature->types = types;
    if (!objc::parse_signature(types, signature->layout)) return nullptr;
    Id self = make_instance(cls);
    state_slot(self) = signature.release();
    return keep(self);
}
void signature_dealloc(Id self, Sel) {
    delete state<SignatureState>(self);
    objc::instance_dispose(self);
}
std::uint64_t signature_count(Id self, Sel) { return state<SignatureState>(self)->layout.args.size(); }
std::uint64_t signature_return_length(Id self, Sel) { return state<SignatureState>(self)->layout.ret.size; }
const char* signature_return_type(Id self, Sel) { return state<SignatureState>(self)->layout.ret.type.c_str(); }
const char* signature_argument_type(Id self, Sel, std::uint64_t index) {
    const auto& args = state<SignatureState>(self)->layout.args;
    if (index >= args.size())
        raise("NSInvalidArgumentException", "argument index %llu out of range", static_cast<unsigned long long>(index));
    return args[index].type.c_str();
}
std::uint64_t signature_frame_length(Id self, Sel) {
    const auto& layout = state<SignatureState>(self)->layout;
    return 16 + layout.stack_bytes + layout.args.size() * 8;
}
bool signature_oneway(Id, Sel) { return false; }
const char* signature_type_string(Id self, Sel) { return state<SignatureState>(self)->types.c_str(); }

// NSInvocation.

struct InvocationState {
    Id signature = nullptr;
    objc::Signature layout;
    std::vector<std::vector<std::uint8_t>> args;
    std::vector<std::uint8_t> result;
    bool retained = false;
};

bool is_object_arg(const objc::Argument& arg) {
    std::size_t i = 0;
    while (i < arg.type.size() && std::strchr("rnNoORV", arg.type[i]) != nullptr) ++i;
    return i < arg.type.size() && arg.type[i] == '@';
}

void invocation_retain_args(InvocationState* s) {
    if (s->retained) return;
    s->retained = true;
    for (std::size_t i = 0; i < s->args.size(); ++i) {
        if (is_object_arg(s->layout.args[i])) {
            Id object;
            std::memcpy(&object, s->args[i].data(), sizeof object);
            objc::retain(object);
        }
    }
}

Id invocation_make(Class cls, Sel, Id signature) {
    if (signature == nullptr) raise("NSInvalidArgumentException", "NSInvocation: nil signature");
    auto s = std::make_unique<InvocationState>();
    s->signature = objc::retain(signature);
    s->layout = state<SignatureState>(signature)->layout;
    for (const objc::Argument& arg : s->layout.args) s->args.emplace_back(arg.size + 8, 0);
    s->result.assign(s->layout.ret.size + 8, 0);
    Id self = make_instance(cls);
    state_slot(self) = s.release();
    return keep(self);
}
void invocation_dealloc(Id self, Sel) {
    if (auto* s = state<InvocationState>(self)) {
        if (s->retained) {
            for (std::size_t i = 0; i < s->args.size(); ++i) {
                if (is_object_arg(s->layout.args[i])) {
                    Id object;
                    std::memcpy(&object, s->args[i].data(), sizeof object);
                    objc::release(object);
                }
            }
        }
        objc::release(s->signature);
        delete s;
    }
    objc::instance_dispose(self);
}
void invocation_set_argument(Id self, Sel, void* value, std::int64_t index) {
    auto* s = state<InvocationState>(self);
    if (index < 0 || static_cast<std::size_t>(index) >= s->args.size()) {
        raise("NSInvalidArgumentException", "NSInvocation: argument index %lld out of range",
              static_cast<long long>(index));
    }
    auto& slot = s->args[static_cast<std::size_t>(index)];
    if (s->retained && is_object_arg(s->layout.args[static_cast<std::size_t>(index)])) {
        Id old;
        Id fresh;
        std::memcpy(&old, slot.data(), sizeof old);
        std::memcpy(&fresh, value, sizeof fresh);
        objc::retain(fresh);
        objc::release(old);
    }
    std::memcpy(slot.data(), value, s->layout.args[static_cast<std::size_t>(index)].size);
}
void invocation_get_argument(Id self, Sel, void* out, std::int64_t index) {
    auto* s = state<InvocationState>(self);
    if (index < 0 || static_cast<std::size_t>(index) >= s->args.size()) {
        raise("NSInvalidArgumentException", "NSInvocation: argument index %lld out of range",
              static_cast<long long>(index));
    }
    std::memcpy(out, s->args[static_cast<std::size_t>(index)].data(),
                s->layout.args[static_cast<std::size_t>(index)].size);
}
void invocation_set_target(Id self, Sel, Id target) { invocation_set_argument(self, nullptr, &target, 0); }
Id invocation_target(Id self, Sel) {
    Id target;
    invocation_get_argument(self, nullptr, &target, 0);
    return target;
}
void invocation_set_selector(Id self, Sel, Sel selector) { invocation_set_argument(self, nullptr, &selector, 1); }
Sel invocation_selector(Id self, Sel) {
    Sel selector;
    invocation_get_argument(self, nullptr, &selector, 1);
    return selector;
}
void invocation_set_return(Id self, Sel, void* value) {
    auto* s = state<InvocationState>(self);
    std::memcpy(s->result.data(), value, s->layout.ret.size);
}
void invocation_get_return(Id self, Sel, void* out) {
    auto* s = state<InvocationState>(self);
    std::memcpy(out, s->result.data(), s->layout.ret.size);
}
void invocation_retain_arguments(Id self, Sel) { invocation_retain_args(state<InvocationState>(self)); }
bool invocation_arguments_retained(Id self, Sel) { return state<InvocationState>(self)->retained; }
Id invocation_signature(Id self, Sel) { return state<InvocationState>(self)->signature; }

void invocation_invoke(Id self, Sel) {
    auto* s = state<InvocationState>(self);
    Id target;
    Sel selector;
    std::memcpy(&target, s->args[0].data(), sizeof target);
    std::memcpy(&selector, s->args[1].data(), sizeof selector);
    if (target == nullptr) {
        std::fill(s->result.begin(), s->result.end(), 0);
        return;
    }
    const Imp imp = objc::lookup_imp(objc::class_of(target), selector, target, s->layout.ret.memory);
    std::vector<void*> pointers;
    for (auto& slot : s->args) pointers.push_back(slot.data());
    objc::call_with(imp, s->layout, pointers.data(), s->result.data());
}
void invocation_invoke_target(Id self, Sel, Id target) {
    invocation_set_target(self, nullptr, target);
    invocation_invoke(self, nullptr);
}

}  // namespace

void define_core() {
    define_nsobject();
    Class root = &objc::g_nsobject_class;
    g_classes.exception = Builder("NSException", root)
                              .ivar("_impl")
                              .cmethod("exceptionWithName:reason:userInfo:", exception_make)
                              .method("initWithName:reason:userInfo:", exception_init)
                              .method("name", exception_name)
                              .method("reason", exception_reason)
                              .method("userInfo", exception_user_info)
                              .method("callStackSymbols", exception_stack)
                              .method("callStackReturnAddresses", exception_stack)
                              .method("raise", exception_raise)
                              .method("description", exception_description)
                              .method("copyWithZone:", exception_copy)
                              .method("dealloc", exception_dealloc)
                              .finish();
    g_classes.pool = Builder("NSAutoreleasePool", root)
                         .ivar("_token")
                         .method("init", pool_init)
                         .method("drain", pool_drain)
                         .method("release", pool_release)
                         .method("retain", pool_retain)
                         .finish();
    g_classes.lock = define_lock<PlainLock>("NSLock");
    g_classes.recursive_lock = define_lock<RecursiveLock>("NSRecursiveLock");
    g_classes.condition = Builder("NSCondition", root)
                              .ivar("_impl")
                              .method("init", lock_init<Condition>)
                              .method("dealloc", lock_dealloc<Condition>)
                              .method("lock", condition_lock)
                              .method("unlock", condition_unlock)
                              .method("tryLock", condition_try)
                              .method("wait", condition_wait)
                              .method("waitUntilDate:", condition_wait_until)
                              .method("signal", condition_signal)
                              .method("broadcast", condition_broadcast)
                              .method("name", lock_get_name<Condition>)
                              .method("setName:", lock_set_name<Condition>)
                              .finish();
    g_classes.signature = Builder("NSMethodSignature", root)
                              .ivar("_impl")
                              .cmethod("signatureWithObjCTypes:", signature_make)
                              .method("numberOfArguments", signature_count)
                              .method("methodReturnLength", signature_return_length)
                              .method("methodReturnType", signature_return_type)
                              .method("getArgumentTypeAtIndex:", signature_argument_type)
                              .method("frameLength", signature_frame_length)
                              .method("isOneway", signature_oneway)
                              .method("_typeString", signature_type_string)
                              .method("dealloc", signature_dealloc)
                              .finish();
    g_classes.invocation = Builder("NSInvocation", root)
                               .ivar("_impl")
                               .cmethod("invocationWithMethodSignature:", invocation_make)
                               .method("setTarget:", invocation_set_target)
                               .method("target", invocation_target)
                               .method("setSelector:", invocation_set_selector, "v24@0:8:16")
                               .method("selector", invocation_selector, ":16@0:8")
                               .method("setArgument:atIndex:", invocation_set_argument)
                               .method("getArgument:atIndex:", invocation_get_argument)
                               .method("setReturnValue:", invocation_set_return)
                               .method("getReturnValue:", invocation_get_return)
                               .method("retainArguments", invocation_retain_arguments)
                               .method("argumentsRetained", invocation_arguments_retained)
                               .method("methodSignature", invocation_signature)
                               .method("invoke", invocation_invoke)
                               .method("invokeWithTarget:", invocation_invoke_target)
                               .method("dealloc", invocation_dealloc)
                               .finish();
}

}  // namespace nightcap::darwin::fnd
