// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdarg>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "nightcap/darwin/foundation.h"
#include "objc/objc_runtime.h"

namespace nightcap::darwin::fnd {

using objc::Class;
using objc::Id;
using objc::Imp;
using objc::Sel;

struct NSRange {
    std::uint64_t location;
    std::uint64_t length;
};

struct FastState {
    std::uint64_t state;
    Id* items;
    std::uint64_t* mutations;
    std::uint64_t extra[5];
};

template <typename T>
struct Enc;
#define NC_ENC(Type, Code)                                \
    template <>                                           \
    struct Enc<Type> {                                    \
        static constexpr const char* code = Code;         \
        static constexpr std::size_t size = sizeof(Type); \
    }
NC_ENC(bool, "c");
NC_ENC(char, "c");
NC_ENC(signed char, "c");
NC_ENC(unsigned char, "C");
NC_ENC(short, "s");
NC_ENC(unsigned short, "S");
NC_ENC(int, "i");
NC_ENC(unsigned, "I");
NC_ENC(long, "q");
NC_ENC(unsigned long, "Q");
NC_ENC(long long, "q");
NC_ENC(unsigned long long, "Q");
NC_ENC(float, "f");
NC_ENC(double, "d");
NC_ENC(const char*, "*");
NC_ENC(objc::Object*, "@");
NC_ENC(objc::ClassRec*, "#");
NC_ENC(void*, "^v");
NC_ENC(objc::Object**, "^@");
NC_ENC(NSRange, "{_NSRange=QQ}");
#undef NC_ENC
template <typename T>
struct Enc<T*> {
    static constexpr const char* code = "^v";
    static constexpr std::size_t size = sizeof(T*);
};
template <>
struct Enc<void> {
    static constexpr const char* code = "v";
    static constexpr std::size_t size = 0;
};

const char* intern_types(std::string types);

template <typename R, typename... A>
const char* encode_method() {
    std::string args;
    std::size_t offset = 16;
    ((args += Enc<A>::code + std::to_string(offset), offset += (Enc<A>::size + 7) / 8 * 8), ...);
    return intern_types(std::string(Enc<R>::code) + std::to_string(offset) + "@0:8" + args);
}

// Defines one class: ivars and methods go in before finish() registers it.
class Builder {
public:
    Builder(const char* name, Class super);

    template <typename S, typename R, typename... A>
    Builder& method(const char* name, R (*fn)(S, Sel, A...)) {
        return method(name, fn, encode_method<R, A...>());
    }
    template <typename S, typename R, typename... A>
    Builder& method(const char* name, R (*fn)(S, Sel, A...), const char* types) {
        objc::class_add_method(cls_, objc::sel_register(name), reinterpret_cast<Imp>(fn), types);
        return *this;
    }
    template <typename S, typename R, typename... A>
    Builder& cmethod(const char* name, R (*fn)(S, Sel, A...)) {
        return cmethod(name, fn, encode_method<R, A...>());
    }
    template <typename S, typename R, typename... A>
    Builder& cmethod(const char* name, R (*fn)(S, Sel, A...), const char* types) {
        objc::class_add_method(cls_->isa, objc::sel_register(name), reinterpret_cast<Imp>(fn), types);
        return *this;
    }
    // For variadic methods and anything else the signature cannot describe.
    template <typename F>
    Builder& raw(const char* name, F fn, const char* types) {
        objc::class_add_method(cls_, objc::sel_register(name), reinterpret_cast<Imp>(fn), types);
        return *this;
    }
    template <typename F>
    Builder& craw(const char* name, F fn, const char* types) {
        objc::class_add_method(cls_->isa, objc::sel_register(name), reinterpret_cast<Imp>(fn), types);
        return *this;
    }
    Builder& ivar(const char* name, std::size_t size = 8);
    Class finish();

private:
    Class cls_;
};

// Every class keeps its C++ state behind the pointer in its first ivar.
inline void*& state_slot(Id self) { return *reinterpret_cast<void**>(reinterpret_cast<char*>(self) + sizeof(void*)); }
template <typename T>
T* state(Id self) {
    return static_cast<T*>(state_slot(self));
}

inline Id as_id(Class cls) { return reinterpret_cast<Id>(cls); }
inline Class as_class(Id object) { return reinterpret_cast<Class>(object); }
inline bool is_kind(Id object, Class cls) {
    if (object == nullptr) return false;
    const Class own = objc::class_of(object);
    return own == cls || objc::class_inherits(own, cls);
}

// Whether the app registered for the Apple event that opens a URL, as Qt does, and that event sent to it.
bool takes_url_events();
void send_url_event(std::string_view url);
// True inside send_url_event.
bool sending_url_event();

// A new owned instance with its state slot zeroed.
Id make_instance(Class cls);
[[gnu::always_inline]] inline Id keep(Id object) {
    return objc::autorelease_return(object, __builtin_return_address(0));
}

template <typename R = Id, typename... A>
R msg(Id receiver, const char* name, A... args) {
    return objc::send<R>(receiver, objc::sel_register(name), args...);
}
template <typename R = Id, typename... A>
R cmsg(Class cls, const char* name, A... args) {
    return objc::send<R>(as_id(cls), objc::sel_register(name), args...);
}

// Calls a block with a plain C signature; its invoke pointer is at offset 16.
template <typename R, typename... A>
R call_block(const void* block, A... args) {
    using Fn = R (*)(const void*, A...);
    return reinterpret_cast<Fn>(*reinterpret_cast<void* const*>(static_cast<const char*>(block) + 16))(block, args...);
}

struct Classes {
    Class string, mutable_string, heap_string, constant_string;
    Class number, null, value, date, uuid, data, mutable_data;
    Class array, mutable_array, dictionary, mutable_dictionary, set, mutable_set;
    Class exception, lock, recursive_lock, condition, pool, thread;
    Class signature, invocation, notification, notification_center;
    Class process_info, bundle, file_manager, url, input_stream;
};
extern Classes g_classes;

std::u16string utf16_of(Id string);
std::string utf8_of(Id string);
Id new_string(std::u16string text);
Id new_string_utf8(std::string_view text);
[[gnu::always_inline]] inline Id string_utf8(std::string_view text) { return keep(new_string_utf8(text)); }
[[gnu::always_inline]] inline Id string_from(std::u16string text) { return keep(new_string(std::move(text))); }
Id constant_string(const char* ascii);  // cached per text, never freed: do not release

Id number_integer(std::int64_t value);
Id number_double(double value);
Id number_bool(bool value);
// kCFBooleanTrue and kCFBooleanFalse: callers compare these by address.
Id boolean_object(bool value);
Id new_array(const std::vector<Id>& items);
[[gnu::always_inline]] inline Id array_from(const std::vector<Id>& items) { return keep(new_array(items)); }
Id new_dictionary_from(const std::vector<std::pair<Id, Id>>& entries);
[[gnu::always_inline]] inline Id dictionary_from(const std::vector<std::pair<Id, Id>>& entries) {
    return keep(new_dictionary_from(entries));
}
Id new_data_from(const void* bytes, std::size_t length);
[[gnu::always_inline]] inline Id data_from(const void* bytes, std::size_t length) {
    return keep(new_data_from(bytes, length));
}
const std::vector<Id>* array_items(Id array);
std::string_view data_view(Id data);
std::size_t hash_of(Id object);
bool equal(Id a, Id b);

[[noreturn]] void raise(const char* name, const char* format, ...) __attribute__((format(printf, 2, 3)));

void define_core();
void define_strings();
void define_values();
void define_attributed_strings();
void define_collections();
Id enumerate_snapshot(std::vector<Id> items);  // autoreleased NSEnumerator
void define_dictionaries();
void define_data();
std::vector<Id> collect_objects(Id first, std::va_list args);
void define_system();
void define_extra();
void define_bundle();
void define_misc();
void define_date_formatter();
void define_runloop();
void define_kvo();
void define_webkit();
void define_gamecontroller();
void define_coreml();
void define_notifications();
void define_capture();
// Routes every other message to the missing-class stand-in, which logs it once.
void add_missing_fallback(Builder& builder);
// Drops the KVO registrations on an object that is being freed.
void kvo_forget(Id object);

std::string main_bundle_root();
Id new_url_from_path(const std::string& path);
[[gnu::always_inline]] inline Id url_from_path(const std::string& path) { return keep(new_url_from_path(path)); }
Id search_path(std::int64_t directory);
Id parse_plist(std::string_view xml, bool dates = false);
// A locale the system has not generated reads as en_US.
struct LocaleFacts {
    std::string decimal = ".", grouping = ",";
    std::string currency_symbol = "$", currency_code = "USD";
    bool currency_first = true, currency_spaced = false;
    bool metric = false;
    int first_weekday = 1;  // 1 is Sunday
    std::string quote_begin = "“", quote_end = "”", alt_quote_begin = "‘", alt_quote_end = "’";
    std::string language_name, territory_name;
    // TR35 patterns for the short date, and the time with seconds.
    std::string short_date = "M/d/yy", time = "h:mm:ss a";
    bool day_first = false;
};
std::string current_locale_identifier();
const LocaleFacts& locale_facts(const std::string& identifier);
// An autoreleased NSError with its description.
Id make_nserror(const char* domain, std::int64_t code, const std::string& text);
FileHandler file_handler();
// The main bundle, then each framework inside it; never freed.
Id known_bundles();
Id user_defaults_object(Id key);
void user_defaults_set(Id key, Id value);  // nil value removes the key
void user_defaults_save();
// A property list from binary (bplist00) or XML bytes; nil when they are neither. Autoreleased.
Id plist_read(std::string_view bytes);
// Nothing when the list holds a value property lists can't.
std::optional<std::string> plist_binary(Id list);
Id user_defaults_keys();

// Run loops. A loop is an NSRunLoop; a source is created from a CFRunLoopSourceContext.
Id runloop_current();
Id runloop_main();
Id runloop_source_create(std::int64_t order, const void* context);
void runloop_add_source(Id loop, Id source, Id mode = nullptr);
void runloop_add_common_mode(Id loop, Id mode);
void runloop_signal_source(Id source);
void runloop_wake(Id loop);
void runloop_stop(Id loop);
int runloop_run(Id loop, double seconds, bool return_after_source, Id mode = nullptr);
double runloop_next_wait(Id loop);
// True when the loop was woken before the timeout.
bool runloop_wait(Id loop, double seconds);
void set_wake_hook(void (*hook)());  // called after any loop is woken, from any thread
void runloop_remove_source(Id loop, Id source, Id mode = nullptr);
void runloop_source_invalidate(Id source);
bool runloop_source_is_valid(Id source);
Id runloop_observer_create(std::uint64_t activities, bool repeats, std::int64_t order, void* callout,
                           const void* context);
void runloop_add_observer(Id loop, Id observer);
bool runloop_contains_observer(Id loop, Id observer);
void runloop_observer_invalidate(Id observer);
bool runloop_is_waiting(Id loop);
// An NSTimer; a block that takes the timer, and no repeat when interval <= 0.
Id runloop_timer_create(double fire_in, double interval, const void* block);
void runloop_add_timer(Id loop, Id timer, Id mode = nullptr);
void runloop_timer_set_next(Id timer, double fire_in);

}
