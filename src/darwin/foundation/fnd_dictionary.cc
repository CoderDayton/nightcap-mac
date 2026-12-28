// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSDictionary, NSMutableDictionary, NSSet and NSMutableSet.

#include <unordered_map>

#include "fnd_string.h"

namespace nightcap::darwin::fnd {

std::size_t hash_of(Id object) { return object == nullptr ? 0 : msg<std::uint64_t>(object, "hash"); }
bool equal(Id a, Id b) { return a == b || (a != nullptr && b != nullptr && msg<bool>(a, "isEqual:", b)); }

namespace {

struct Table {
    struct Entry {
        std::size_t hash;
        Id key;
        Id value;
    };
    std::uint64_t mutations = 0;  // watched by fast enumeration
    std::vector<Entry> entries;
    std::unordered_multimap<std::size_t, std::size_t> index;

    long find(Id key) const {
        const std::size_t h = hash_of(key);
        const auto [first, last] = index.equal_range(h);
        for (auto it = first; it != last; ++it) {
            if (equal(entries[it->second].key, key)) return static_cast<long>(it->second);
        }
        return -1;
    }
    void put(Id key, Id value, bool copy_key) {
        const long at = find(key);
        if (at >= 0) {
            Id old = entries[static_cast<std::size_t>(at)].value;
            entries[static_cast<std::size_t>(at)].value = objc::retain(value);
            objc::release(old);
            return;
        }
        const std::size_t h = hash_of(key);
        ++mutations;
        entries.push_back({h, copy_key ? msg(key, "copy") : objc::retain(key), objc::retain(value)});
        index.emplace(h, entries.size() - 1);
    }
    void erase_at(std::size_t at) {
        ++mutations;
        const Entry doomed = entries[at];
        const auto [first, last] = index.equal_range(doomed.hash);
        for (auto it = first; it != last; ++it) {
            if (it->second == at) {
                index.erase(it);
                break;
            }
        }
        const std::size_t end = entries.size() - 1;
        if (at != end) {
            const auto [f2, l2] = index.equal_range(entries[end].hash);
            for (auto it = f2; it != l2; ++it) {
                if (it->second == end) {
                    it->second = at;
                    break;
                }
            }
            entries[at] = entries[end];
        }
        entries.pop_back();
        objc::release(doomed.key);
        objc::release(doomed.value);
    }
    void remove(Id key) {
        const long at = find(key);
        if (at >= 0) erase_at(static_cast<std::size_t>(at));
    }
    void clear() {
        while (!entries.empty()) erase_at(entries.size() - 1);
    }
    ~Table() { clear(); }
};

Table& table_of(Id self) { return *state<Table>(self); }
Id adopt_table(Id self) {
    state_slot(self) = new Table;
    return self;
}
void table_dealloc(Id self, Sel) {
    delete state<Table>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

bool is_dictionary(Id object) { return object != nullptr && is_kind(object, g_classes.dictionary); }
bool is_set(Id object) { return object != nullptr && is_kind(object, g_classes.set); }

// Dictionaries.

Id dict_init(Id self, Sel) { return adopt_table(self); }
Id dict_init_objects(Id self, Sel, Id* values, Id* keys, std::uint64_t count) {
    adopt_table(self);
    for (std::uint64_t i = 0; i < count; ++i) table_of(self).put(keys[i], values[i], true);
    return self;
}
Id dict_init_dictionary(Id self, Sel, Id other) {
    adopt_table(self);
    if (is_dictionary(other)) {
        for (const auto& e : table_of(other).entries) table_of(self).put(e.key, e.value, true);
    }
    return self;
}
Id dict_init_array_keys(Id self, Sel, Id values, Id keys) {
    adopt_table(self);
    const auto *v = array_items(values), *k = array_items(keys);
    for (std::size_t i = 0; v != nullptr && k != nullptr && i < v->size() && i < k->size(); ++i)
        table_of(self).put((*k)[i], (*v)[i], true);
    return self;
}
Id dict_init_pairs(Id self, Sel, Id first, ...) {
    adopt_table(self);
    std::va_list args;
    va_start(args, first);
    for (Id value = first; value != nullptr;) {
        Id key = va_arg(args, Id);
        if (key == nullptr) break;
        table_of(self).put(key, value, true);
        value = va_arg(args, Id);
    }
    va_end(args);
    return self;
}
Id dict_init_capacity(Id self, Sel, std::uint64_t) { return adopt_table(self); }

Id dict_make(Class cls, Sel) { return keep(adopt_table(objc::instance_create(cls))); }
Id dict_make_one(Class cls, Sel, Id value, Id key) {
    Id self = adopt_table(objc::instance_create(cls));
    table_of(self).put(key, value, true);
    return keep(self);
}
Id dict_make_dictionary(Class cls, Sel, Id other) {
    return keep(dict_init_dictionary(objc::instance_create(cls), nullptr, other));
}
Id dict_make_arrays(Class cls, Sel, Id values, Id keys) {
    return keep(dict_init_array_keys(objc::instance_create(cls), nullptr, values, keys));
}
Id dict_make_objects(Class cls, Sel, Id* values, Id* keys, std::uint64_t count) {
    return keep(dict_init_objects(objc::instance_create(cls), nullptr, values, keys, count));
}
Id dict_make_pairs(Class cls, Sel, Id first, ...) {
    Id self = adopt_table(objc::instance_create(cls));
    std::va_list args;
    va_start(args, first);
    for (Id value = first; value != nullptr;) {
        Id key = va_arg(args, Id);
        if (key == nullptr) break;
        table_of(self).put(key, value, true);
        value = va_arg(args, Id);
    }
    va_end(args);
    return keep(self);
}
Id dict_make_capacity(Class cls, Sel, std::uint64_t) { return dict_make(cls, nullptr); }

std::uint64_t dict_count(Id self, Sel) { return table_of(self).entries.size(); }
Id dict_get(Id self, Sel, Id key) {
    if (key == nullptr) return nullptr;
    const long at = table_of(self).find(key);
    return at < 0 ? nullptr : table_of(self).entries[static_cast<std::size_t>(at)].value;
}
Id dict_all_keys(Id self, Sel) {
    std::vector<Id> keys;
    for (const auto& e : table_of(self).entries) keys.push_back(e.key);
    return array_from(keys);
}
Id dict_all_values(Id self, Sel) {
    std::vector<Id> values;
    for (const auto& e : table_of(self).entries) values.push_back(e.value);
    return array_from(values);
}
Id dict_key_enumerator(Id self, Sel) {
    std::vector<Id> keys;
    for (const auto& e : table_of(self).entries) keys.push_back(e.key);
    return enumerate_snapshot(std::move(keys));
}
Id dict_object_enumerator(Id self, Sel) {
    std::vector<Id> values;
    for (const auto& e : table_of(self).entries) values.push_back(e.value);
    return enumerate_snapshot(std::move(values));
}
bool dict_equal_to(Id self, Sel, Id other) {
    if (!is_dictionary(other)) return false;
    const Table &a = table_of(self), &b = table_of(other);
    if (a.entries.size() != b.entries.size()) return false;
    for (const auto& e : a.entries) {
        const long at = b.find(e.key);
        if (at < 0 || !equal(e.value, b.entries[static_cast<std::size_t>(at)].value)) return false;
    }
    return true;
}
std::uint64_t dict_hash(Id self, Sel) { return table_of(self).entries.size(); }
void dict_enumerate(Id self, Sel, const void* block) {
    const auto snapshot = table_of(self).entries;
    for (const auto& e : snapshot) {
        bool stop = false;
        call_block<void>(block, e.key, e.value, &stop);
        if (stop) break;
    }
}
Id dict_description(Id self, Sel) {
    std::string out = "{";
    for (const auto& e : table_of(self).entries) {
        out += "\n    " + utf8_of(msg(e.key, "description")) + " = " + utf8_of(msg(e.value, "description")) + ";";
    }
    return string_utf8(out + "\n}");
}
Id dict_copy(Id self, Sel, void*) {
    if (objc::class_of(self) == g_classes.dictionary) return objc::retain(self);
    return dict_init_dictionary(objc::instance_create(g_classes.dictionary), nullptr, self);
}
Id dict_mutable_copy(Id self, Sel, void*) {
    return dict_init_dictionary(objc::instance_create(g_classes.mutable_dictionary), nullptr, self);
}

void dict_set(Id self, Sel, Id value, Id key) {
    if (key == nullptr || value == nullptr) raise("NSInvalidArgumentException", "attempt to insert nil key or value");
    table_of(self).put(key, value, true);
}
void dict_set_keyed(Id self, Sel, Id value, Id key) {
    if (value == nullptr)
        table_of(self).remove(key);
    else
        dict_set(self, nullptr, value, key);
}
void dict_remove(Id self, Sel, Id key) { table_of(self).remove(key); }
void dict_remove_all(Id self, Sel) { table_of(self).clear(); }
void dict_add_entries(Id self, Sel, Id other) {
    if (!is_dictionary(other)) return;
    const auto snapshot = table_of(other).entries;
    for (const auto& e : snapshot) table_of(self).put(e.key, e.value, true);
}
void dict_set_dictionary(Id self, Sel, Id other) {
    if (self == other) return;
    table_of(self).clear();
    dict_add_entries(self, nullptr, other);
}

// Sets.

Id set_init(Id self, Sel) { return adopt_table(self); }
Id set_init_array(Id self, Sel, Id array) {
    adopt_table(self);
    if (const auto* items = array_items(array)) {
        for (Id item : *items) table_of(self).put(item, nullptr, false);
    }
    return self;
}
Id set_init_set(Id self, Sel, Id other) {
    adopt_table(self);
    if (is_set(other)) {
        for (const auto& e : table_of(other).entries) table_of(self).put(e.key, nullptr, false);
    }
    return self;
}
Id set_init_objects(Id self, Sel, Id first, ...) {
    adopt_table(self);
    std::va_list args;
    va_start(args, first);
    for (Id item : collect_objects(first, args)) table_of(self).put(item, nullptr, false);
    va_end(args);
    return self;
}
Id set_init_count(Id self, Sel, Id* objects, std::uint64_t count) {
    adopt_table(self);
    for (std::uint64_t i = 0; i < count; ++i) table_of(self).put(objects[i], nullptr, false);
    return self;
}
Id set_make(Class cls, Sel) { return keep(adopt_table(objc::instance_create(cls))); }
Id set_make_one(Class cls, Sel, Id object) {
    Id self = adopt_table(objc::instance_create(cls));
    table_of(self).put(object, nullptr, false);
    return keep(self);
}
Id set_make_array(Class cls, Sel, Id array) { return keep(set_init_array(objc::instance_create(cls), nullptr, array)); }
Id set_make_set(Class cls, Sel, Id other) { return keep(set_init_set(objc::instance_create(cls), nullptr, other)); }
Id set_make_objects(Class cls, Sel, Id first, ...) {
    Id self = adopt_table(objc::instance_create(cls));
    std::va_list args;
    va_start(args, first);
    for (Id item : collect_objects(first, args)) table_of(self).put(item, nullptr, false);
    va_end(args);
    return keep(self);
}
Id set_make_capacity(Class cls, Sel, std::uint64_t) { return set_make(cls, nullptr); }
Id set_init_capacity(Id self, Sel, std::uint64_t) { return adopt_table(self); }

std::uint64_t set_count(Id self, Sel) { return table_of(self).entries.size(); }
Id set_member(Id self, Sel, Id object) {
    const long at = table_of(self).find(object);
    return at < 0 ? nullptr : table_of(self).entries[static_cast<std::size_t>(at)].key;
}
bool set_contains(Id self, Sel, Id object) { return table_of(self).find(object) >= 0; }
Id set_any(Id self, Sel) { return table_of(self).entries.empty() ? nullptr : table_of(self).entries.front().key; }
Id set_all(Id self, Sel) { return dict_all_keys(self, nullptr); }
Id set_enumerator(Id self, Sel) { return dict_key_enumerator(self, nullptr); }
bool set_equal_to(Id self, Sel, Id other) {
    if (!is_set(other) || table_of(self).entries.size() != table_of(other).entries.size()) return false;
    for (const auto& e : table_of(self).entries) {
        if (table_of(other).find(e.key) < 0) return false;
    }
    return true;
}
bool set_subset(Id self, Sel, Id other) {
    if (!is_set(other)) return false;
    for (const auto& e : table_of(self).entries) {
        if (table_of(other).find(e.key) < 0) return false;
    }
    return true;
}
Id set_copy(Id self, Sel, void*) {
    if (objc::class_of(self) == g_classes.set) return objc::retain(self);
    return set_init_set(objc::instance_create(g_classes.set), nullptr, self);
}
Id set_mutable_copy(Id self, Sel, void*) {
    return set_init_set(objc::instance_create(g_classes.mutable_set), nullptr, self);
}
void set_enumerate(Id self, Sel, const void* block) {
    const auto snapshot = table_of(self).entries;
    for (const auto& e : snapshot) {
        bool stop = false;
        call_block<void>(block, e.key, &stop);
        if (stop) break;
    }
}
void set_add(Id self, Sel, Id object) { table_of(self).put(object, nullptr, false); }
void set_remove(Id self, Sel, Id object) { table_of(self).remove(object); }
void set_union(Id self, Sel, Id other) {
    if (!is_set(other)) return;
    const auto snapshot = table_of(other).entries;
    for (const auto& e : snapshot) table_of(self).put(e.key, nullptr, false);
}
void set_minus(Id self, Sel, Id other) {
    if (!is_set(other)) return;
    const auto snapshot = table_of(other).entries;
    for (const auto& e : snapshot) table_of(self).remove(e.key);
}
Id set_description(Id self, Sel) {
    std::string out = "{(";
    for (const auto& e : table_of(self).entries) out += "\n    " + utf8_of(msg(e.key, "description"));
    return string_utf8(out + "\n)}");
}

std::uint64_t table_fast(Id self, Sel, FastState* out, Id* buffer, std::uint64_t length) {
    Table& table = table_of(self);
    const auto& entries = table.entries;
    out->mutations = &table.mutations;
    out->items = buffer;
    std::uint64_t n = 0;
    while (n < length && out->state < entries.size()) buffer[n++] = entries[out->state++].key;
    return n;
}

// Missing keys map to NSNull, as key-value coding does.
Id dict_values_for_keys(Id self, Sel, Id keys) {
    std::vector<std::pair<Id, Id>> entries;
    const auto count = keys != nullptr ? msg<std::uint64_t>(keys, "count") : 0;
    for (std::uint64_t i = 0; i < count; ++i) {
        Id key = msg(keys, "objectAtIndex:", i);
        Id value = dict_get(self, nullptr, key);
        entries.emplace_back(key, value != nullptr ? value : cmsg(g_classes.null, "null"));
    }
    return dictionary_from(entries);
}
Id dict_file_type(Id self, Sel) { return dict_get(self, nullptr, constant_string("NSFileType")); }

}  // namespace

Id new_dictionary_from(const std::vector<std::pair<Id, Id>>& entries) {
    Id self = adopt_table(objc::instance_create(g_classes.dictionary));
    for (const auto& [key, value] : entries) table_of(self).put(key, value, true);
    return self;
}

void define_dictionaries() {
    Class root = &objc::g_nsobject_class;
    g_classes.dictionary = Builder("NSDictionary", root)
                               .ivar("_impl")
                               .cmethod("dictionary", dict_make)
                               .cmethod("dictionaryWithObject:forKey:", dict_make_one)
                               .cmethod("dictionaryWithDictionary:", dict_make_dictionary)
                               .cmethod("dictionaryWithObjects:forKeys:", dict_make_arrays)
                               .cmethod("dictionaryWithObjects:forKeys:count:", dict_make_objects)
                               .craw("dictionaryWithObjectsAndKeys:", dict_make_pairs, "@24@0:8@16")
                               .method("init", dict_init)
                               .method("initWithDictionary:", dict_init_dictionary)
                               .method("initWithObjects:forKeys:", dict_init_array_keys)
                               .method("initWithObjects:forKeys:count:", dict_init_objects)
                               .raw("initWithObjectsAndKeys:", dict_init_pairs, "@24@0:8@16")
                               .method("count", dict_count)
                               .method("objectForKey:", dict_get)
                               .method("objectForKeyedSubscript:", dict_get)
                               .method("valueForKey:", dict_get)
                               .method("dictionaryWithValuesForKeys:", dict_values_for_keys)
                               .method("fileType", dict_file_type)
                               .method("allKeys", dict_all_keys)
                               .method("allValues", dict_all_values)
                               .method("keyEnumerator", dict_key_enumerator)
                               .method("objectEnumerator", dict_object_enumerator)
                               .method("isEqualToDictionary:", dict_equal_to)
                               .method("isEqual:", dict_equal_to)
                               .method("hash", dict_hash)
                               .method("enumerateKeysAndObjectsUsingBlock:", dict_enumerate)
                               .method("description", dict_description)
                               .method("copyWithZone:", dict_copy)
                               .method("mutableCopyWithZone:", dict_mutable_copy)
                               .method("countByEnumeratingWithState:objects:count:", table_fast)
                               .method("dealloc", table_dealloc)
                               .finish();
    g_classes.mutable_dictionary = Builder("NSMutableDictionary", g_classes.dictionary)
                                       .cmethod("dictionaryWithCapacity:", dict_make_capacity)
                                       .method("initWithCapacity:", dict_init_capacity)
                                       .method("setObject:forKey:", dict_set)
                                       .method("setObject:forKeyedSubscript:", dict_set_keyed)
                                       .method("setValue:forKey:", dict_set_keyed)
                                       .method("removeObjectForKey:", dict_remove)
                                       .method("removeAllObjects", dict_remove_all)
                                       .method("addEntriesFromDictionary:", dict_add_entries)
                                       .method("setDictionary:", dict_set_dictionary)
                                       .finish();
    g_classes.set = Builder("NSSet", root)
                        .ivar("_impl")
                        .cmethod("set", set_make)
                        .cmethod("setWithObject:", set_make_one)
                        .cmethod("setWithArray:", set_make_array)
                        .cmethod("setWithSet:", set_make_set)
                        .craw("setWithObjects:", set_make_objects, "@24@0:8@16")
                        .method("init", set_init)
                        .method("initWithArray:", set_init_array)
                        .method("initWithSet:", set_init_set)
                        .method("initWithObjects:count:", set_init_count)
                        .raw("initWithObjects:", set_init_objects, "@24@0:8@16")
                        .method("count", set_count)
                        .method("member:", set_member)
                        .method("containsObject:", set_contains)
                        .method("anyObject", set_any)
                        .method("allObjects", set_all)
                        .method("objectEnumerator", set_enumerator)
                        .method("isEqualToSet:", set_equal_to)
                        .method("isEqual:", set_equal_to)
                        .method("isSubsetOfSet:", set_subset)
                        .method("hash", dict_hash)
                        .method("description", set_description)
                        .method("copyWithZone:", set_copy)
                        .method("mutableCopyWithZone:", set_mutable_copy)
                        .method("enumerateObjectsUsingBlock:", set_enumerate)
                        .method("countByEnumeratingWithState:objects:count:", table_fast)
                        .method("dealloc", table_dealloc)
                        .finish();
    g_classes.mutable_set = Builder("NSMutableSet", g_classes.set)
                                .cmethod("setWithCapacity:", set_make_capacity)
                                .method("initWithCapacity:", set_init_capacity)
                                .method("addObject:", set_add)
                                .method("removeObject:", set_remove)
                                .method("removeAllObjects", dict_remove_all)
                                .method("unionSet:", set_union)
                                .method("minusSet:", set_minus)
                                .finish();
}

}  // namespace nightcap::darwin::fnd
