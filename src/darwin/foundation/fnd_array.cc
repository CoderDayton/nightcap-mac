// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSArray, NSMutableArray, NSEnumerator and fast enumeration.

#include <algorithm>
#include <functional>

#include "fnd_string.h"

namespace nightcap::darwin::fnd {

namespace {

using Items = std::vector<Id>;
Items& items_of(Id self) { return *state<Items>(self); }

// Structure-change counter in the ivar after _impl; fast enumeration watches it.
std::uint64_t& mutations_of(Id self) {
    return *reinterpret_cast<std::uint64_t*>(reinterpret_cast<char*>(self) + 2 * sizeof(void*));
}

Id adopt(Id self, const Items& source) {
    auto* items = new Items(source);
    for (Id item : *items) objc::retain(item);
    state_slot(self) = items;
    return self;
}

Items from_array(Id array) {
    const Items* source = array_items(array);
    return source != nullptr ? *source : Items{};
}

void check_index(const Items& items, std::uint64_t index) {
    if (index >= items.size()) {
        raise("NSRangeException", "index %llu beyond bounds [0 .. %zu]", static_cast<unsigned long long>(index),
              items.empty() ? 0 : items.size() - 1);
    }
}

Id array_init(Id self, Sel) { return adopt(self, {}); }
Id array_init_array(Id self, Sel, Id other) { return adopt(self, from_array(other)); }
Id array_init_count(Id self, Sel, Id* objects, std::uint64_t count) {
    return adopt(self, Items(objects, objects + count));
}
Id array_init_objects(Id self, Sel, Id first, ...) {
    std::va_list args;
    va_start(args, first);
    Items items = collect_objects(first, args);
    va_end(args);
    return adopt(self, items);
}
Id array_init_capacity(Id self, Sel, std::uint64_t) { return adopt(self, {}); }
void array_dealloc(Id self, Sel) {
    if (auto* items = state<Items>(self)) {
        for (Id item : *items) objc::release(item);
        delete items;
        state_slot(self) = nullptr;
    }
    objc::instance_dispose(self);
}

Id make_empty(Class cls, Sel) { return keep(array_init(objc::instance_create(cls), nullptr)); }
Id make_one(Class cls, Sel, Id object) {
    const Items items{object};
    return keep(adopt(objc::instance_create(cls), items));
}
Id make_array(Class cls, Sel, Id other) { return keep(array_init_array(objc::instance_create(cls), nullptr, other)); }
Id make_count(Class cls, Sel, Id* objects, std::uint64_t count) {
    return keep(array_init_count(objc::instance_create(cls), nullptr, objects, count));
}
Id make_objects(Class cls, Sel, Id first, ...) {
    std::va_list args;
    va_start(args, first);
    Items items = collect_objects(first, args);
    va_end(args);
    return keep(adopt(objc::instance_create(cls), items));
}
Id make_capacity(Class cls, Sel, std::uint64_t) { return make_empty(cls, nullptr); }

std::uint64_t array_count(Id self, Sel) { return items_of(self).size(); }
Id array_object_at(Id self, Sel, std::uint64_t index) {
    check_index(items_of(self), index);
    return items_of(self)[index];
}
Id array_first(Id self, Sel) { return items_of(self).empty() ? nullptr : items_of(self).front(); }
Id array_last(Id self, Sel) { return items_of(self).empty() ? nullptr : items_of(self).back(); }
// Concurrent enumeration runs in order; reverse walks from the end.
std::uint64_t array_index_passing(Id self, Sel, std::uint64_t options, const void* block) {
    constexpr std::uint64_t kReverse = 1 << 1;
    const Items items = items_of(self);
    const std::size_t count = items.size();
    signed char stop = 0;
    for (std::size_t n = 0; n < count && stop == 0; ++n) {
        const std::size_t i = (options & kReverse) != 0 ? count - 1 - n : n;
        if (call_block<signed char>(block, items[i], static_cast<std::uint64_t>(i), &stop) != 0) return i;
    }
    return 0x7fffffffffffffffULL;
}
std::uint64_t array_index_of(Id self, Sel, Id object) {
    const Items& items = items_of(self);
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (equal(items[i], object)) return i;
    }
    return 0x7fffffffffffffffULL;
}
std::uint64_t array_index_of_identical(Id self, Sel, Id object) {
    const Items& items = items_of(self);
    const auto it = std::find(items.begin(), items.end(), object);
    return it == items.end() ? 0x7fffffffffffffffULL : static_cast<std::uint64_t>(it - items.begin());
}
bool array_contains(Id self, Sel, Id object) { return array_index_of(self, nullptr, object) != 0x7fffffffffffffffULL; }
bool array_equal_to(Id self, Sel, Id other) {
    if (other == nullptr || !is_kind(other, g_classes.array)) return false;
    const Items &a = items_of(self), &b = items_of(other);
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](Id x, Id y) { return equal(x, y); });
}
std::uint64_t array_hash(Id self, Sel) { return items_of(self).size(); }
Id array_adding(Id self, Sel, Id object) {
    Items items = items_of(self);
    items.push_back(object);
    return array_from(items);
}
Id array_adding_array(Id self, Sel, Id other) {
    Items items = items_of(self);
    const Items more = from_array(other);
    items.insert(items.end(), more.begin(), more.end());
    return array_from(items);
}
Id array_subarray(Id self, Sel, NSRange range) {
    const Items& items = items_of(self);
    if (range.location > items.size() || range.length > items.size() - range.location) {
        raise("NSRangeException", "range {%llu, %llu} out of bounds", static_cast<unsigned long long>(range.location),
              static_cast<unsigned long long>(range.length));
    }
    return array_from(Items(items.begin() + static_cast<std::ptrdiff_t>(range.location),
                            items.begin() + static_cast<std::ptrdiff_t>(range.location + range.length)));
}
Id array_joined(Id self, Sel, Id separator) {
    std::u16string out;
    const std::u16string sep = utf16_of(separator);
    bool first = true;
    for (Id item : items_of(self)) {
        if (!first) out += sep;
        first = false;
        out += utf16_of(is_string(item) ? item : msg(item, "description"));
    }
    return string_from(out);
}
Id array_description(Id self, Sel) {
    std::string out = "(";
    bool first = true;
    for (Id item : items_of(self)) {
        out += first ? "\n    " : ",\n    ";
        first = false;
        out += utf8_of(msg(item, "description"));
    }
    return string_utf8(out + "\n)");
}
Id array_copy(Id self, Sel, void*) {
    if (objc::class_of(self) == g_classes.array) return objc::retain(self);
    return adopt(objc::instance_create(g_classes.array), items_of(self));
}
Id array_mutable_copy(Id self, Sel, void*) {
    return adopt(objc::instance_create(g_classes.mutable_array), items_of(self));
}
void array_get_objects(Id self, Sel, Id* out, NSRange range) {
    const Items& items = items_of(self);
    for (std::uint64_t i = 0; i < range.length && range.location + i < items.size(); ++i)
        out[i] = items[range.location + i];
}

void array_enumerate(Id self, Sel, const void* block) {
    const Items items = items_of(self);
    for (std::size_t i = 0; i < items.size(); ++i) {
        bool stop = false;
        call_block<void>(block, items[i], static_cast<std::uint64_t>(i), &stop);
        if (stop) break;
    }
}
void array_perform(Id self, Sel, Sel selector) {
    for (Id item : Items(items_of(self))) objc::send<void>(item, selector);
}
void array_perform_with(Id self, Sel, Sel selector, Id object) {
    for (Id item : Items(items_of(self))) objc::send<void>(item, selector, object);
}

Id sorted_by(Id self, const std::function<bool(Id, Id)>& less) {
    Items items = items_of(self);
    std::stable_sort(items.begin(), items.end(), less);
    return array_from(items);
}
Id array_sorted_comparator(Id self, Sel, const void* block) {
    return sorted_by(self, [block](Id a, Id b) { return call_block<std::int64_t>(block, a, b) < 0; });
}
Id array_sorted_selector(Id self, Sel, Sel selector) {
    return sorted_by(self, [selector](Id a, Id b) { return objc::send<std::int64_t>(a, selector, b) < 0; });
}

std::uint64_t array_fast_enumerate(Id self, Sel, FastState* state, Id*, std::uint64_t) {
    Items& items = items_of(self);
    if (state->state != 0) return 0;
    state->state = 1;
    state->items = items.data();
    state->mutations = &mutations_of(self);
    return items.size();
}

void mutable_add(Id self, Sel, Id object) {
    if (object == nullptr) raise("NSInvalidArgumentException", "attempt to insert nil object");
    items_of(self).push_back(objc::retain(object));
    ++mutations_of(self);
}
void mutable_insert(Id self, Sel, Id object, std::uint64_t index) {
    Items& items = items_of(self);
    if (index > items.size()) check_index(items, index);
    items.insert(items.begin() + static_cast<std::ptrdiff_t>(index), objc::retain(object));
    ++mutations_of(self);
}
void mutable_remove_at(Id self, Sel, std::uint64_t index) {
    Items& items = items_of(self);
    check_index(items, index);
    Id doomed = items[index];
    items.erase(items.begin() + static_cast<std::ptrdiff_t>(index));
    ++mutations_of(self);
    objc::release(doomed);
}
void mutable_remove_last(Id self, Sel) {
    if (!items_of(self).empty()) mutable_remove_at(self, nullptr, items_of(self).size() - 1);
}
void mutable_remove(Id self, Sel, Id object) {
    for (std::size_t i = items_of(self).size(); i-- > 0;) {
        if (equal(items_of(self)[i], object)) mutable_remove_at(self, nullptr, i);
    }
}
void mutable_remove_all(Id self, Sel) {
    Items doomed;
    doomed.swap(items_of(self));
    ++mutations_of(self);
    for (Id item : doomed) objc::release(item);
}
void mutable_replace(Id self, Sel, std::uint64_t index, Id object) {
    Items& items = items_of(self);
    check_index(items, index);
    Id old = items[index];
    items[index] = objc::retain(object);
    objc::release(old);
}
void mutable_add_array(Id self, Sel, Id other) {
    for (Id item : from_array(other)) mutable_add(self, nullptr, item);
}
void mutable_remove_array(Id self, Sel, Id other) {
    for (Id item : from_array(other)) mutable_remove(self, nullptr, item);
}
void mutable_exchange(Id self, Sel, std::uint64_t a, std::uint64_t b) {
    Items& items = items_of(self);
    check_index(items, a);
    check_index(items, b);
    std::swap(items[a], items[b]);
}
void mutable_sort_comparator(Id self, Sel, const void* block) {
    std::stable_sort(items_of(self).begin(), items_of(self).end(),
                     [block](Id a, Id b) { return call_block<std::int64_t>(block, a, b) < 0; });
}
void mutable_sort_selector(Id self, Sel, Sel selector) {
    std::stable_sort(items_of(self).begin(), items_of(self).end(),
                     [selector](Id a, Id b) { return objc::send<std::int64_t>(a, selector, b) < 0; });
}

// NSEnumerator walks a snapshot, so the collection may change meanwhile.
struct EnumState {
    Items items;
    std::size_t next = 0;
};
[[gnu::always_inline]] inline Id make_enumerator(Items items) {
    Id self = make_instance(objc::class_named("NSEnumerator"));
    auto* s = new EnumState{std::move(items), 0};
    for (Id item : s->items) objc::retain(item);
    state_slot(self) = s;
    return keep(self);
}
Id enumerator_next(Id self, Sel) {
    auto* s = state<EnumState>(self);
    return s->next < s->items.size() ? s->items[s->next++] : nullptr;
}
Id enumerator_all(Id self, Sel) {
    auto* s = state<EnumState>(self);
    return array_from(Items(s->items.begin() + static_cast<std::ptrdiff_t>(s->next), s->items.end()));
}
void enumerator_dealloc(Id self, Sel) {
    if (auto* s = state<EnumState>(self)) {
        for (Id item : s->items) objc::release(item);
        delete s;
    }
    objc::instance_dispose(self);
}
std::uint64_t enumerator_fast(Id self, Sel, FastState* state_out, Id* buffer, std::uint64_t length) {
    auto* s = state<EnumState>(self);
    state_out->mutations = &state_out->extra[0];
    state_out->items = buffer;
    std::uint64_t n = 0;
    while (n < length && s->next < s->items.size()) buffer[n++] = s->items[s->next++];
    return n;
}
Id array_enumerator(Id self, Sel) { return make_enumerator(items_of(self)); }
Id array_reverse_enumerator(Id self, Sel) {
    Items items = items_of(self);
    std::reverse(items.begin(), items.end());
    return make_enumerator(std::move(items));
}

}  // namespace

std::vector<Id> collect_objects(Id first, std::va_list args) {
    Items items;
    for (Id item = first; item != nullptr; item = va_arg(args, Id)) items.push_back(item);
    return items;
}

const std::vector<Id>* array_items(Id array) {
    return array != nullptr && is_kind(array, g_classes.array) ? state<Items>(array) : nullptr;
}
Id new_array(const std::vector<Id>& items) { return adopt(objc::instance_create(g_classes.array), items); }
Id enumerate_snapshot(std::vector<Id> items) { return make_enumerator(std::move(items)); }

void define_collections() {
    Class root = &objc::g_nsobject_class;
    g_classes.array = Builder("NSArray", root)
                          .ivar("_impl")
                          .ivar("_mutations")
                          .cmethod("array", make_empty)
                          .cmethod("arrayWithObject:", make_one)
                          .cmethod("arrayWithArray:", make_array)
                          .cmethod("arrayWithObjects:count:", make_count)
                          .craw("arrayWithObjects:", make_objects, "@24@0:8@16")
                          .method("init", array_init)
                          .method("initWithArray:", array_init_array)
                          .method("initWithObjects:count:", array_init_count)
                          .raw("initWithObjects:", array_init_objects, "@24@0:8@16")
                          .method("count", array_count)
                          .method("objectAtIndex:", array_object_at)
                          .method("objectAtIndexedSubscript:", array_object_at)
                          .method("firstObject", array_first)
                          .method("lastObject", array_last)
                          .method("indexOfObject:", array_index_of)
                          .method("indexOfObjectIdenticalTo:", array_index_of_identical)
                          .method("indexOfObjectWithOptions:passingTest:", array_index_passing)
                          .method("containsObject:", array_contains)
                          .method("isEqualToArray:", array_equal_to)
                          .method("isEqual:", array_equal_to)
                          .method("hash", array_hash)
                          .method("arrayByAddingObject:", array_adding)
                          .method("arrayByAddingObjectsFromArray:", array_adding_array)
                          .method("subarrayWithRange:", array_subarray)
                          .method("componentsJoinedByString:", array_joined)
                          .method("description", array_description)
                          .method("copyWithZone:", array_copy)
                          .method("mutableCopyWithZone:", array_mutable_copy)
                          .method("getObjects:range:", array_get_objects)
                          .method("enumerateObjectsUsingBlock:", array_enumerate)
                          .method("makeObjectsPerformSelector:", array_perform, "v24@0:8:16")
                          .method("makeObjectsPerformSelector:withObject:", array_perform_with, "v32@0:8:16@24")
                          .method("sortedArrayUsingComparator:", array_sorted_comparator)
                          .method("sortedArrayUsingSelector:", array_sorted_selector, "@24@0:8:16")
                          .method("objectEnumerator", array_enumerator)
                          .method("reverseObjectEnumerator", array_reverse_enumerator)
                          .method("countByEnumeratingWithState:objects:count:", array_fast_enumerate)
                          .method("dealloc", array_dealloc)
                          .finish();
    g_classes.mutable_array = Builder("NSMutableArray", g_classes.array)
                                  .cmethod("arrayWithCapacity:", make_capacity)
                                  .method("initWithCapacity:", array_init_capacity)
                                  .method("addObject:", mutable_add)
                                  .method("insertObject:atIndex:", mutable_insert)
                                  .method("removeObjectAtIndex:", mutable_remove_at)
                                  .method("removeLastObject", mutable_remove_last)
                                  .method("removeObject:", mutable_remove)
                                  .method("removeAllObjects", mutable_remove_all)
                                  .method("replaceObjectAtIndex:withObject:", mutable_replace)
                                  .method("setObject:atIndexedSubscript:", mutable_replace)
                                  .method("addObjectsFromArray:", mutable_add_array)
                                  .method("removeObjectsInArray:", mutable_remove_array)
                                  .method("exchangeObjectAtIndex:withObjectAtIndex:", mutable_exchange)
                                  .method("sortUsingComparator:", mutable_sort_comparator)
                                  .method("sortUsingSelector:", mutable_sort_selector, "v24@0:8:16")
                                  .finish();
    Builder("NSEnumerator", root)
        .ivar("_impl")
        .method("nextObject", enumerator_next)
        .method("allObjects", enumerator_all)
        .method("countByEnumeratingWithState:objects:count:", enumerator_fast)
        .method("dealloc", enumerator_dealloc)
        .finish();
}

}  // namespace nightcap::darwin::fnd
