// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Key-value observing on NSObject, for keys whose owner announces changes with
// will/didChangeValueForKey:. Setters are not swizzled, so a key notifies only
// where our classes call those two.

#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "fnd.h"

namespace nightcap::darwin::fnd {
namespace {

constexpr std::uint64_t kNew = 1, kOld = 2, kInitial = 4, kPrior = 8;

struct Observation {
    Id observer;
    std::string key;
    std::uint64_t options;
    void* context;
};

std::mutex g_lock;

std::map<Id, std::vector<Observation>>& observations() {
    static std::map<Id, std::vector<Observation>> table;
    return table;
}

std::vector<Observation> observers_of(Id object, const std::string& key) {
    const std::lock_guard guard(g_lock);
    std::vector<Observation> out;
    const auto found = observations().find(object);
    if (found == observations().end()) return out;
    for (const Observation& o : found->second) {
        if (o.key == key) out.push_back(o);
    }
    return out;
}

// Only getters that return an object are read; others report no value.
Id current_value(Id object, const std::string& key) {
    const Sel sel = objc::sel_register(key.c_str());
    for (Class cls = objc::class_of(object); cls != nullptr; cls = objc::class_super(cls)) {
        const objc::MethodEntry* method = objc::class_find_method(cls, sel);
        if (method == nullptr) continue;
        if (method->types == nullptr || method->types[0] != '@') return nullptr;
        return objc::send<Id>(object, sel);
    }
    return nullptr;
}

void notify(Id object, const std::string& key, const Observation& o, Id old_value, bool prior) {
    std::vector<std::pair<Id, Id>> change{{constant_string("kind"), number_integer(1)}};
    if (prior) change.emplace_back(constant_string("notificationIsPrior"), number_bool(true));
    if ((o.options & kOld) != 0)
        change.emplace_back(constant_string("old"), old_value != nullptr ? old_value : cmsg(g_classes.null, "null"));
    if (!prior && (o.options & kNew) != 0) {
        Id value = current_value(object, key);
        change.emplace_back(constant_string("new"), value != nullptr ? value : cmsg(g_classes.null, "null"));
    }
    msg<void>(o.observer, "observeValueForKeyPath:ofObject:change:context:", keep(new_string_utf8(key)), object,
              dictionary_from(change), o.context);
}

void add_observer(Id self, Sel, Id observer, Id path, std::uint64_t options, void* context) {
    if (observer == nullptr || path == nullptr) return;
    const std::string key = utf8_of(path);
    {
        const std::lock_guard guard(g_lock);
        observations()[self].push_back(Observation{observer, key, options, context});
    }
    if ((options & kInitial) != 0)
        notify(self, key, Observation{observer, key, options & ~kOld, context}, nullptr, false);
}

void remove_matching(Id self, Id observer, Id path, bool any_context, void* context) {
    if (path == nullptr) return;
    const std::string key = utf8_of(path);
    const std::lock_guard guard(g_lock);
    const auto found = observations().find(self);
    if (found == observations().end()) return;
    auto& list = found->second;
    for (auto it = list.rbegin(); it != list.rend(); ++it) {
        if (it->observer == observer && it->key == key && (any_context || it->context == context)) {
            list.erase(std::next(it).base());
            break;
        }
    }
    if (list.empty()) observations().erase(found);
}
void remove_observer(Id self, Sel, Id observer, Id path) { remove_matching(self, observer, path, true, nullptr); }
void remove_observer_context(Id self, Sel, Id observer, Id path, void* context) {
    remove_matching(self, observer, path, false, context);
}

// Old values wait here between will- and didChange.
std::map<std::pair<Id, std::string>, Id>& pending() {
    static std::map<std::pair<Id, std::string>, Id> table;
    return table;
}

void will_change(Id self, Sel, Id key_string) {
    if (key_string == nullptr) return;
    const std::string key = utf8_of(key_string);
    const std::vector<Observation> list = observers_of(self, key);
    if (list.empty()) return;
    Id old_value = current_value(self, key);
    if (old_value != nullptr) objc::retain(old_value);
    {
        const std::lock_guard guard(g_lock);
        Id& slot = pending()[{self, key}];
        if (slot != nullptr) objc::release(slot);
        slot = old_value;
    }
    for (const Observation& o : list) {
        if ((o.options & kPrior) != 0) notify(self, key, o, old_value, true);
    }
}

void did_change(Id self, Sel, Id key_string) {
    if (key_string == nullptr) return;
    const std::string key = utf8_of(key_string);
    Id old_value = nullptr;
    {
        const std::lock_guard guard(g_lock);
        const auto found = pending().find({self, key});
        if (found != pending().end()) {
            old_value = found->second;
            pending().erase(found);
        }
    }
    for (const Observation& o : observers_of(self, key)) notify(self, key, o, old_value, false);
    if (old_value != nullptr) objc::release(old_value);
}

void observe_default(Id, Sel, Id, Id, Id, void*) {}

template <typename R, typename... A>
void add(const char* name, R (*fn)(Id, Sel, A...)) {
    objc::class_add_method(&objc::g_nsobject_class, objc::sel_register(name), reinterpret_cast<Imp>(fn),
                           encode_method<R, A...>());
}

}  // namespace

void define_kvo() {
    add("addObserver:forKeyPath:options:context:", add_observer);
    add("removeObserver:forKeyPath:", remove_observer);
    add("removeObserver:forKeyPath:context:", remove_observer_context);
    add("willChangeValueForKey:", will_change);
    add("didChangeValueForKey:", did_change);
    add("observeValueForKeyPath:ofObject:change:context:", observe_default);
}

void kvo_forget(Id object) {
    const std::lock_guard guard(g_lock);
    observations().erase(object);
}

}  // namespace nightcap::darwin::fnd
