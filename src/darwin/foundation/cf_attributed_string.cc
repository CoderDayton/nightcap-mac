// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CFMutableAttributedString: UTF-16 text and runs of one attribute
// dictionary each, with equal neighbours merged after every change.

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "fnd.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

using namespace fnd;
using CFIndex = long;

struct Range {
    CFIndex location;
    CFIndex length;
};
struct NSRangeOut {
    std::uint64_t location;
    std::uint64_t length;
};

struct Run {
    std::size_t length;
    Id attributes;  // retained
};

struct AttributedState {
    std::u16string text;
    std::vector<Run> runs;  // lengths sum to text.size()
};

AttributedState& attributed_of(Id self) { return *state<AttributedState>(self); }

// The run holding index, and where it starts; runs.size() past the end.
std::size_t run_at(const AttributedState& s, std::size_t index, std::size_t& start) {
    start = 0;
    for (std::size_t i = 0; i < s.runs.size(); ++i) {
        if (index < start + s.runs[i].length) return i;
        start += s.runs[i].length;
    }
    return s.runs.size();
}

// Makes a run start at index and returns that run's position.
std::size_t split(AttributedState& s, std::size_t index) {
    std::size_t start = 0;
    const std::size_t i = run_at(s, index, start);
    if (i == s.runs.size() || start == index) return i;
    const std::size_t head = index - start;
    Run tail{s.runs[i].length - head, objc::retain(s.runs[i].attributes)};
    s.runs[i].length = head;
    s.runs.insert(s.runs.begin() + static_cast<std::ptrdiff_t>(i) + 1, tail);
    return i + 1;
}

void merge(AttributedState& s) {
    std::vector<Run> merged;
    for (Run& run : s.runs) {
        if (run.length == 0) {
            objc::release(run.attributes);
        } else if (!merged.empty() && equal(merged.back().attributes, run.attributes)) {
            merged.back().length += run.length;
            objc::release(run.attributes);
        } else {
            merged.push_back(run);
        }
    }
    s.runs = std::move(merged);
}

// The range clamped to the text; false when it starts past the end.
bool clamp(const AttributedState& s, Range range, std::size_t& from, std::size_t& to) {
    if (range.location < 0 || range.length < 0 || static_cast<std::size_t>(range.location) > s.text.size())
        return false;
    from = static_cast<std::size_t>(range.location);
    to = std::min(s.text.size(), from + static_cast<std::size_t>(range.length));
    return true;
}

template <typename Change>
void change_attributes(Id self, Range range, Change change) {
    AttributedState& s = attributed_of(self);
    std::size_t from = 0, to = 0;
    if (!clamp(s, range, from, to) || from == to) return;
    const std::size_t first = split(s, from);
    const std::size_t last = split(s, to);
    for (std::size_t i = first; i < last; ++i) {
        Id next = msg(s.runs[i].attributes, "mutableCopy");
        change(next);
        objc::release(s.runs[i].attributes);
        s.runs[i].attributes = next;
    }
    merge(s);
}

Id attributed_string(Id self, Sel) { return string_from(attributed_of(self).text); }
std::uint64_t attributed_length(Id self, Sel) { return attributed_of(self).text.size(); }
Id attributed_attributes_at(Id self, Sel, std::uint64_t index, NSRangeOut* effective) {
    const AttributedState& s = attributed_of(self);
    std::size_t start = 0;
    const std::size_t i = run_at(s, index, start);
    if (i == s.runs.size())
        raise("NSRangeException", "index %llu out of bounds; string length %zu", static_cast<unsigned long long>(index),
              s.text.size());
    if (effective != nullptr) *effective = {start, s.runs[i].length};
    return s.runs[i].attributes;
}
void attributed_dealloc(Id self, Sel) {
    if (auto* s = state<AttributedState>(self)) {
        for (Run& run : s->runs) objc::release(run.attributes);
        delete s;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

Class g_mutable_attributed;
void ensure_attributed_classes();

Id attributed_create_mutable(void*, CFIndex) {
    ensure_attributed_classes();
    Id object = make_instance(g_mutable_attributed);
    state_slot(object) = new AttributedState;
    return object;
}

// Inserted text takes the attributes of the first character it replaces, or
// of the character before it.
void attributed_replace(Id self, Range range, Id replacement) {
    AttributedState& s = attributed_of(self);
    std::size_t from = 0, to = 0;
    if (!clamp(s, range, from, to)) return;
    const std::u16string inserted = replacement != nullptr ? utf16_of(replacement) : std::u16string();
    Id attributes = nullptr;
    std::size_t start = 0;
    if (!s.runs.empty()) {
        const std::size_t probe = from < to || from == 0 ? std::min(from, s.text.size() - 1) : from - 1;
        attributes = objc::retain(s.runs[run_at(s, probe, start)].attributes);
    } else {
        attributes = new_dictionary_from({});
    }
    const std::size_t first = split(s, from);
    const std::size_t last = split(s, to);
    for (std::size_t i = first; i < last; ++i) objc::release(s.runs[i].attributes);
    s.runs.erase(s.runs.begin() + static_cast<std::ptrdiff_t>(first),
                 s.runs.begin() + static_cast<std::ptrdiff_t>(last));
    if (!inserted.empty()) {
        s.runs.insert(s.runs.begin() + static_cast<std::ptrdiff_t>(first), Run{inserted.size(), attributes});
    } else {
        objc::release(attributes);
    }
    s.text.replace(from, to - from, inserted);
    merge(s);
}

void attributed_set(Id self, Range range, Id name, Id value) {
    if (name == nullptr || value == nullptr) return;
    change_attributes(self, range, [&](Id attributes) { msg<void>(attributes, "setObject:forKey:", value, name); });
}

void apply_to_all(Id self, Id attributes) {
    const Range all{0, static_cast<CFIndex>(attributed_of(self).text.size())};
    if (attributes != nullptr && all.length > 0) {
        Id keys = msg(attributes, "allKeys");
        const auto count = msg<std::uint64_t>(keys, "count");
        for (std::uint64_t i = 0; i < count; ++i) {
            Id key = msg(keys, "objectAtIndex:", i);
            attributed_set(self, all, key, msg(attributes, "objectForKey:", key));
        }
    }
}

Id attributed_create(void*, Id string, Id attributes) {
    Id self = attributed_create_mutable(nullptr, 0);
    attributed_replace(self, Range{0, 0}, string);
    apply_to_all(self, attributes);
    return self;
}

void attributed_remove(Id self, Range range, Id name) {
    if (name == nullptr) return;
    change_attributes(self, range, [&](Id attributes) { msg<void>(attributes, "removeObjectForKey:", name); });
}

// The Objective-C side, over the same runs.
Range range_of(NSRange range) {
    return Range{static_cast<CFIndex>(range.location), static_cast<CFIndex>(range.length)};
}
Id objc_init(Id self, Sel) {
    state_slot(self) = new AttributedState;
    return self;
}
Id objc_init_string(Id self, Sel, Id string) {
    objc_init(self, nullptr);
    attributed_replace(self, Range{0, 0}, string);
    return self;
}
Id objc_init_string_attributes(Id self, Sel, Id string, Id attributes) {
    objc_init_string(self, nullptr, string);
    apply_to_all(self, attributes);
    return self;
}
void objc_add_attribute(Id self, Sel, Id name, Id value, NSRange range) {
    attributed_set(self, range_of(range), name, value);
}
void objc_remove_attribute(Id self, Sel, Id name, NSRange range) { attributed_remove(self, range_of(range), name); }
void objc_replace(Id self, Sel, NSRange range, Id string) { attributed_replace(self, range_of(range), string); }

void ensure_attributed_classes() {
    static std::once_flag once;
    std::call_once(once, [] {
        Class immutable = Builder("NSAttributedString", &objc::g_nsobject_class)
                              .ivar("_impl")
                              .method("init", objc_init)
                              .method("initWithString:", objc_init_string)
                              .method("initWithString:attributes:", objc_init_string_attributes)
                              .method("string", attributed_string)
                              .method("length", attributed_length)
                              .method("attributesAtIndex:effectiveRange:", attributed_attributes_at)
                              .method("dealloc", attributed_dealloc)
                              .finish();
        g_mutable_attributed = Builder("NSMutableAttributedString", immutable)
                                   .method("addAttribute:value:range:", objc_add_attribute)
                                   .method("removeAttribute:range:", objc_remove_attribute)
                                   .method("replaceCharactersInRange:withString:", objc_replace)
                                   .finish();
    });
}

}  // namespace

namespace fnd {
void define_attributed_strings() { ensure_attributed_classes(); }
}  // namespace fnd

void register_cf_attributed_string(loader::HostLibrary& library) {
    define(library, "_CFAttributedStringCreateMutable", &attributed_create_mutable);
    define(library, "_CFAttributedStringCreate", &attributed_create);
    define(library, "_CFAttributedStringReplaceString", &attributed_replace);
    define(library, "_CFAttributedStringSetAttribute", &attributed_set);
    define(library, "_CFAttributedStringRemoveAttribute", &attributed_remove);
}

}  // namespace nightcap::darwin
