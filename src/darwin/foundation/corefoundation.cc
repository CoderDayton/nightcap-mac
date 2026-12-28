// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CoreFoundation as a thin C layer over Foundation. CF types are toll-free
// bridged: a CFStringRef is an NSString, a CFArrayRef an NSArray, and so on,
// so most functions send one message. Functions named Create or Copy return
// an owned reference; the rest return borrowed ones.

#include <chrono>
#include <cwctype>
#include <fstream>
#include <map>
#include <mutex>

#include "fnd_string.h"
#include "libsystem/client_heap.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/foundation.h"
#include "registry.h"

namespace nightcap::darwin {
void ensure_foundation_defined();
}

namespace nightcap::darwin::objc {
void* make_ehtype(Class cls);
}

namespace nightcap::darwin {

void* cf_allocator_null();
fnd::Id cf_client_allocator(void* allocator);
void cf_allocator_deallocate(fnd::Id allocator, void* pointer);

namespace {

using namespace fnd;

using CFIndex = long;
struct CFRange {
    CFIndex location;
    CFIndex length;
};

enum TypeId : unsigned long {
    kTypeOther = 0,
    kTypeNull = 2,
    kTypeString = 7,
    kTypeDictionary = 18,
    kTypeArray = 19,
    kTypeSet = 20,
    kTypeData = 21,
    kTypeNumber = 22,
    kTypeBoolean = 23,
    kTypeDate = 24,
    kTypeUuid = 25,
    kTypeBag = 26,
    kTypeBundle = 27,
    kTypeRunLoop = 28,
    kTypeUrl = 29,
    kTypeSource = 30,
    kTypeTimeZone = 31,
};

constexpr std::uint32_t kEncMacRoman = 0, kEncAscii = 0x600, kEncLatin1 = 0x201, kEncWinLatin1 = 0x500;
constexpr std::uint32_t kEncUtf8 = 0x08000100, kEncUtf16 = 0x100, kEncUtf16BE = 0x10000100, kEncUtf16LE = 0x14000100;
constexpr CFIndex kNotFound = -1;

Id owned(Id object) { return objc::retain(object); }
Id owned_new(Id object) { return objc::take_autoreleased(object); }

Id true_object() { return boolean_object(true); }
Id false_object() { return boolean_object(false); }

// ---- Type identity.

Class g_raw_array_class = nullptr;

unsigned long type_of(Id object) {
    if (object == nullptr) return kTypeOther;
    if (object == true_object() || object == false_object()) return kTypeBoolean;
    const struct {
        Class cls;
        unsigned long id;
    } kinds[] = {
        {g_classes.string, kTypeString},
        {g_classes.array, kTypeArray},
        {g_raw_array_class, kTypeArray},
        {g_classes.dictionary, kTypeDictionary},
        {g_classes.set, kTypeSet},
        {g_classes.data, kTypeData},
        {g_classes.number, kTypeNumber},
        {g_classes.null, kTypeNull},
        {g_classes.date, kTypeDate},
        {g_classes.uuid, kTypeUuid},
        {g_classes.url, kTypeUrl},
        {g_classes.bundle, kTypeBundle},
        {objc::class_named("NSRunLoop"), kTypeRunLoop},
        {objc::class_named("__NSCFRunLoopSource"), kTypeSource},
        {objc::class_named("NSTimeZone"), kTypeTimeZone},
    };
    for (const auto& kind : kinds) {
        if (is_kind(object, kind.cls)) return kind.id;
    }
    // Other frameworks' CF types (CoreText, CoreGraphics) carry their own ID.
    const objc::Sel type_selector = objc::sel_register("_cfTypeID");
    if (objc::find_imp(objc::class_of(object), type_selector) != nullptr)
        return objc::send<unsigned long>(object, type_selector);
    return kTypeOther;
}

Id cf_retain(Id object) { return object != nullptr ? objc::retain(object) : nullptr; }
void cf_release(Id object) {
    if (object != nullptr) objc::release(object);
}
unsigned long cf_type_id(Id object) { return type_of(object); }
std::uint64_t cf_hash(Id object) { return object != nullptr ? msg<std::uint64_t>(object, "hash") : 0; }
bool cf_equal(Id a, Id b) { return equal(a, b); }
Id cf_copy_description(Id object) { return object == nullptr ? nullptr : owned(msg(object, "description")); }
Id cf_copy_type_description(unsigned long type) {
    static const std::map<unsigned long, const char*> names{
        {kTypeNull, "CFNull"},        {kTypeString, "CFString"},   {kTypeDictionary, "CFDictionary"},
        {kTypeArray, "CFArray"},      {kTypeSet, "CFSet"},         {kTypeData, "CFData"},
        {kTypeNumber, "CFNumber"},    {kTypeBoolean, "CFBoolean"}, {kTypeDate, "CFDate"},
        {kTypeUuid, "CFUUID"},        {kTypeBag, "CFBag"},         {kTypeBundle, "CFBundle"},
        {kTypeRunLoop, "CFRunLoop"},  {kTypeUrl, "CFURL"},         {kTypeSource, "CFRunLoopSource"},
        {kTypeTimeZone, "CFTimeZone"}};
    const auto name = names.find(type);
    return name == names.end() ? nullptr : new_string_utf8(name->second);
}

// ---- Strings.

bool decode_bytes(const std::uint8_t* bytes, std::size_t size, std::uint32_t encoding, std::u16string& out) {
    switch (encoding) {
    case kEncUtf8: out = to16(std::string_view(reinterpret_cast<const char*>(bytes), size)); return true;
    case kEncAscii:
    case kEncLatin1:
    case kEncMacRoman:
    case kEncWinLatin1:
        for (std::size_t i = 0; i < size; ++i) out.push_back(bytes[i]);
        return true;
    case kEncUtf16:
    case kEncUtf16LE:
    case kEncUtf16BE: {
        bool big = encoding == kEncUtf16BE;
        std::size_t i = 0;
        if (encoding == kEncUtf16 && size >= 2 &&
            ((bytes[0] == 0xfe && bytes[1] == 0xff) || (bytes[0] == 0xff && bytes[1] == 0xfe))) {
            big = bytes[0] == 0xfe;
            i = 2;
        }
        for (; i + 1 < size; i += 2)
            out.push_back(static_cast<char16_t>(big ? bytes[i] << 8 | bytes[i + 1] : bytes[i + 1] << 8 | bytes[i]));
        return true;
    }
    default: return false;
    }
}

// Appends one code point; false when the encoding cannot hold it.
bool encode_point(std::uint32_t cp, std::uint32_t encoding, std::string& out) {
    switch (encoding) {
    case kEncUtf8: {
        const char16_t units[2] = {static_cast<char16_t>(cp), 0};
        if (cp < 0x10000) {
            out += to8(std::u16string_view(units, 1));
        } else {
            const std::uint32_t v = cp - 0x10000;
            const char16_t pair[2] = {
                static_cast<char16_t>(0xd800 + (v >> 10)), static_cast<char16_t>(0xdc00 + (v & 0x3ff))};
            out += to8(std::u16string_view(pair, 2));
        }
        return true;
    }
    case kEncAscii:
        if (cp > 0x7f) return false;
        out.push_back(static_cast<char>(cp));
        return true;
    case kEncLatin1:
    case kEncMacRoman:
    case kEncWinLatin1:
        if (cp > 0xff) return false;
        out.push_back(static_cast<char>(cp));
        return true;
    case kEncUtf16:
    case kEncUtf16LE:
    case kEncUtf16BE: {
        const auto put = [&](std::uint16_t unit) {
            if (encoding == kEncUtf16BE) {
                out.push_back(static_cast<char>(unit >> 8));
                out.push_back(static_cast<char>(unit & 0xff));
            } else {
                out.push_back(static_cast<char>(unit & 0xff));
                out.push_back(static_cast<char>(unit >> 8));
            }
        };
        if (cp < 0x10000) {
            put(static_cast<std::uint16_t>(cp));
        } else {
            const std::uint32_t v = cp - 0x10000;
            put(static_cast<std::uint16_t>(0xd800 + (v >> 10)));
            put(static_cast<std::uint16_t>(0xdc00 + (v & 0x3ff)));
        }
        return true;
    }
    default: return false;
    }
}

Id cf_string_with_cstring(void*, const char* text, std::uint32_t encoding) {
    if (text == nullptr) return nullptr;
    std::u16string units;
    if (!decode_bytes(reinterpret_cast<const std::uint8_t*>(text), std::strlen(text), encoding, units)) return nullptr;
    return new_string(std::move(units));
}
Id cf_string_with_bytes(void*, const std::uint8_t* bytes, CFIndex size, std::uint32_t encoding, bool) {
    std::u16string units;
    if (bytes == nullptr || !decode_bytes(bytes, static_cast<std::size_t>(size), encoding, units)) return nullptr;
    return new_string(std::move(units));
}
Id cf_string_with_characters(void*, const char16_t* chars, CFIndex count) {
    return new_string(std::u16string(chars, static_cast<std::size_t>(count)));
}
Id cf_string_mutable_copy(void*, CFIndex, Id string) {
    return string == nullptr ? nullptr : msg(string, "mutableCopy");
}
CFIndex cf_string_length(Id string) { return static_cast<CFIndex>(msg<std::uint64_t>(string, "length")); }

CFIndex cf_string_get_bytes(Id string, CFRange range, std::uint32_t encoding, std::uint8_t loss, bool,
                            std::uint8_t* buffer, CFIndex capacity, CFIndex* used) {
    const std::u16string all = utf16_of(string);
    std::size_t begin = static_cast<std::size_t>(std::max<CFIndex>(range.location, 0));
    const std::size_t end = std::min(all.size(), begin + static_cast<std::size_t>(std::max<CFIndex>(range.length, 0)));
    std::string out;
    std::size_t at = begin;
    while (at < end) {
        std::uint32_t cp = all[at];
        std::size_t units = 1;
        if (cp >= 0xd800 && cp < 0xdc00 && at + 1 < end) {
            cp = 0x10000 + ((cp - 0xd800) << 10) + (all[at + 1] - 0xdc00);
            units = 2;
        }
        std::string piece;
        if (!encode_point(cp, encoding, piece)) {
            if (loss == 0) break;
            piece.assign(1, static_cast<char>(loss));
        }
        if (buffer != nullptr && out.size() + piece.size() > static_cast<std::size_t>(capacity)) break;
        out += piece;
        at += units;
    }
    if (buffer != nullptr) std::memcpy(buffer, out.data(), out.size());
    if (used != nullptr) *used = static_cast<CFIndex>(out.size());
    return static_cast<CFIndex>(at - begin);
}

bool cf_string_get_cstring(Id string, char* buffer, CFIndex size, std::uint32_t encoding) {
    const CFRange all{0, cf_string_length(string)};
    CFIndex used = 0;
    const CFIndex done = cf_string_get_bytes(string, all, encoding, 0, false, nullptr, 0, &used);
    if (done != all.length || used + 1 > size) return false;
    cf_string_get_bytes(string, all, encoding, 0, false, reinterpret_cast<std::uint8_t*>(buffer), size, nullptr);
    buffer[used] = '\0';
    return true;
}

const char* cf_string_cstring_ptr(Id string, std::uint32_t encoding) {
    if (encoding == kEncUtf8) return utf8_pointer(string);
    if (encoding != kEncAscii && encoding != kEncMacRoman) return nullptr;
    const char* text = utf8_pointer(string);
    for (const char* p = text; *p != '\0'; ++p) {
        if (static_cast<unsigned char>(*p) > 0x7f) return nullptr;
    }
    return text;
}

CFIndex cf_string_max_size(CFIndex length, std::uint32_t encoding) {
    switch (encoding) {
    case kEncUtf8: return length * 3;
    case kEncAscii:
    case kEncLatin1:
    case kEncMacRoman:
    case kEncWinLatin1: return length;
    case kEncUtf16:
    case kEncUtf16LE:
    case kEncUtf16BE: return length * 2 + 2;
    default: return kNotFound;
    }
}

std::uint32_t cf_string_system_encoding() { return kEncMacRoman; }

char16_t fold(char16_t c) { return static_cast<char16_t>(std::towlower(c)); }

CFIndex cf_string_compare(Id a, Id b, std::uint64_t options) {
    std::u16string x = utf16_of(a), y = utf16_of(b);
    if ((options & 1) != 0) {
        for (auto& c : x) c = fold(c);
        for (auto& c : y) c = fold(c);
    }
    return x < y ? -1 : x > y ? 1 : 0;
}

bool cf_string_find(Id string, Id needle, CFRange range, std::uint64_t options, CFRange* result) {
    std::u16string hay = utf16_of(string), find = utf16_of(needle);
    const std::size_t begin = static_cast<std::size_t>(std::max<CFIndex>(range.location, 0));
    const std::size_t end = std::min(hay.size(), begin + static_cast<std::size_t>(std::max<CFIndex>(range.length, 0)));
    if (find.empty() || end < begin || end - begin < find.size()) return false;
    if ((options & 1) != 0) {
        for (auto& c : hay) c = fold(c);
        for (auto& c : find) c = fold(c);
    }
    const bool backwards = (options & 4) != 0, anchored = (options & 8) != 0;
    const std::size_t last = end - find.size();
    for (std::size_t step = 0; begin + step <= last; ++step) {
        const std::size_t at = backwards ? last - step : begin + step;
        if (anchored && at != (backwards ? last : begin)) return false;
        if (hay.compare(at, find.size(), find) == 0) {
            if (result != nullptr) *result = {static_cast<CFIndex>(at), static_cast<CFIndex>(find.size())};
            return true;
        }
    }
    return false;
}

bool cf_string_has_prefix(Id string, Id prefix) {
    const std::u16string text = utf16_of(string), head = utf16_of(prefix);
    return text.size() >= head.size() && text.compare(0, head.size(), head) == 0;
}

void cf_string_uppercase(Id string, void*) {
    std::u16string text = utf16_of(string);
    for (auto& c : text) c = static_cast<char16_t>(std::towupper(c));
    msg<void>(string, "setString:", string_from(std::move(text)));
}

bool cf_string_has_suffix(Id string, Id suffix) {
    const std::u16string text = utf16_of(string), tail = utf16_of(suffix);
    return text.size() >= tail.size() && text.compare(text.size() - tail.size(), tail.size(), tail) == 0;
}

// The locale only changes how a Mac compares some scripts; a plain search is the same here.
bool cf_string_find_locale(Id string, Id needle, CFRange range, std::uint64_t options, Id, CFRange* result) {
    return cf_string_find(string, needle, range, options, result);
}

// Direct access to the UTF-16 text, valid until the string changes; NULL for strings stored another way.
const char16_t* cf_string_characters_ptr(Id string) {
    const StringState* state = string == nullptr ? nullptr : text_state(string);
    return state == nullptr ? nullptr : state->text.data();
}
void cf_string_get_characters(Id string, CFRange range, char16_t* buffer) {
    if (buffer == nullptr || range.length <= 0 || range.location < 0) return;
    const std::u16string text = utf16_of(string);
    const auto from = std::min(text.size(), static_cast<std::size_t>(range.location));
    const auto count = std::min(text.size() - from, static_cast<std::size_t>(range.length));
    std::memcpy(buffer, text.data() + from, count * sizeof(char16_t));
}
char16_t cf_string_character_at(Id string, CFIndex index) {
    return msg<std::uint16_t>(string, "characterAtIndex:", static_cast<std::uint64_t>(index));
}

// A NoCopy string owns the caller's buffer; this one copies it, so the buffer goes back now.
void release_handed_buffer(void* deallocator, const void* buffer) {
    if (buffer == nullptr || deallocator == cf_allocator_null()) return;
    if (Id custom = cf_client_allocator(deallocator)) {
        cf_allocator_deallocate(custom, const_cast<void*>(buffer));
        return;
    }
    free_client_block(const_cast<void*>(buffer));
}
Id cf_string_with_characters_no_copy(void*, const char16_t* chars, CFIndex count, void* deallocator) {
    Id string = chars == nullptr && count != 0 ? nullptr : cf_string_with_characters(nullptr, chars, count);
    release_handed_buffer(deallocator, chars);
    return string;
}
Id cf_string_with_cstring_no_copy(void*, const char* text, std::uint32_t encoding, void* deallocator) {
    Id string = cf_string_with_cstring(nullptr, text, encoding);
    release_handed_buffer(deallocator, text);
    return string;
}

// Linux file names are UTF-8 as they are; a Mac would decompose them for HFS+.
Id cf_string_from_file_system(void*, const char* path) { return cf_string_with_cstring(nullptr, path, kEncUtf8); }
bool cf_string_file_system(Id string, char* buffer, CFIndex size) {
    return string != nullptr && buffer != nullptr && cf_string_get_cstring(string, buffer, size, kEncUtf8);
}
CFIndex cf_string_file_system_size(Id string) { return cf_string_length(string) * 3 + 1; }

bool is_high_surrogate(char16_t c) { return c >= 0xd800 && c < 0xdc00; }
bool is_low_surrogate(char16_t c) { return c >= 0xdc00 && c < 0xe000; }
char32_t point_at(const std::u16string& text, std::size_t at, std::size_t* units) {
    if (is_high_surrogate(text[at]) && at + 1 < text.size() && is_low_surrogate(text[at + 1])) {
        *units = 2;
        return 0x10000 + ((static_cast<char32_t>(text[at]) - 0xd800) << 10) + (text[at + 1] - 0xdc00);
    }
    *units = 1;
    return text[at];
}
std::size_t point_before(const std::u16string& text, std::size_t at) {
    return at >= 2 && is_low_surrogate(text[at - 1]) && is_high_surrogate(text[at - 2]) ? at - 2 : at - 1;
}
// Marks, selectors, skin tones and tags that belong to the character before them.
bool joins_previous(char32_t cp) {
    return (cp >= 0x300 && cp <= 0x36f) || (cp >= 0x1ab0 && cp <= 0x1aff) || (cp >= 0x1dc0 && cp <= 0x1dff) ||
           (cp >= 0x20d0 && cp <= 0x20ff) || (cp >= 0xfe00 && cp <= 0xfe0f) || (cp >= 0xfe20 && cp <= 0xfe2f) ||
           (cp >= 0x1f3fb && cp <= 0x1f3ff) || (cp >= 0xe0020 && cp <= 0xe007f) || (cp >= 0xe0100 && cp <= 0xe01ef) ||
           cp == 0x200d;
}
bool is_regional(char32_t cp) { return cp >= 0x1f1e6 && cp <= 0x1f1ff; }
// What the cursor treats as one character: a surrogate pair, a base with its marks, a flag, or an emoji ZWJ
// sequence.
CFRange cf_string_composed_range(Id string, CFIndex index) {
    const std::u16string text = utf16_of(string);
    if (index < 0 || static_cast<std::size_t>(index) >= text.size()) return {index, 0};
    std::size_t start = static_cast<std::size_t>(index), units = 0;
    if (start > 0 && is_low_surrogate(text[start]) && is_high_surrogate(text[start - 1])) --start;
    while (start > 0) {
        const std::size_t before = point_before(text, start);
        if (!joins_previous(point_at(text, start, &units)) && point_at(text, before, &units) != 0x200d) break;
        start = before;
    }
    // Regional indicators pair into flags, counted from the start of their run.
    if (is_regional(point_at(text, start, &units))) {
        std::size_t run = 0;
        for (std::size_t at = start; at >= 2 && is_regional(point_at(text, at - 2, &units)); at -= 2) ++run;
        if (run % 2 == 1) start -= 2;
    }
    std::size_t end = start;
    char32_t previous = point_at(text, end, &units);
    end += units;
    if (is_regional(previous) && end < text.size() && is_regional(point_at(text, end, &units))) end += units;
    while (end < text.size()) {
        const char32_t cp = point_at(text, end, &units);
        if (!joins_previous(cp) && previous != 0x200d) break;
        previous = cp;
        end += units;
    }
    return {static_cast<CFIndex>(start), static_cast<CFIndex>(end - start)};
}

// Apple's predefined set numbers, as the client passes them.
Id cf_character_set_predefined(CFIndex which) {
    static const std::map<CFIndex, const char*> names{
        {1, "controlCharacterSet"},         {2, "whitespaceCharacterSet"},    {3, "whitespaceAndNewlineCharacterSet"},
        {4, "decimalDigitCharacterSet"},    {5, "letterCharacterSet"},        {6, "lowercaseLetterCharacterSet"},
        {7, "uppercaseLetterCharacterSet"}, {10, "alphanumericCharacterSet"}, {11, "punctuationCharacterSet"},
        {14, "symbolCharacterSet"},         {15, "newlineCharacterSet"}};
    static std::mutex lock;
    static std::map<CFIndex, Id> made;
    const auto name = names.find(which);
    if (name == names.end()) return nullptr;
    const std::lock_guard guard(lock);
    Id& slot = made[which];
    if (slot == nullptr) slot = objc::retain(cmsg(objc::class_named("NSCharacterSet"), name->second));
    return slot;
}
bool cf_character_set_member(Id set, char16_t c) {
    return set != nullptr && msg<bool>(set, "characterIsMember:", static_cast<std::uint16_t>(c));
}

// ---- Collections.

Id cf_array_create(void*, const Id* values, CFIndex count, const void*) {
    return new_array(std::vector<Id>(values, values + count));
}
CFIndex cf_array_count(Id array) { return static_cast<CFIndex>(msg<std::uint64_t>(array, "count")); }
Id cf_array_value_at(Id array, CFIndex index) {
    return index < 0 || index >= cf_array_count(array)
               ? nullptr
               : msg(array, "objectAtIndex:", static_cast<std::uint64_t>(index));
}
void cf_array_apply(Id array, CFRange range, void (*function)(const void*, void*), void* context) {
    for (CFIndex i = range.location; i < range.location + range.length && i < cf_array_count(array); ++i) {
        function(cf_array_value_at(array, i), context);
    }
}

Id cf_dictionary_create(void*, const Id* keys, const Id* values, CFIndex count, const void*, const void*) {
    return owned_new(cmsg(g_classes.dictionary, "dictionaryWithObjects:forKeys:count:", values, keys,
                          static_cast<std::uint64_t>(count)));
}
Id cf_dictionary_create_mutable(void*, CFIndex, const void*, const void*) {
    return msg(cmsg(g_classes.mutable_dictionary, "alloc"), "init");
}
CFIndex cf_dictionary_count(Id dictionary) { return static_cast<CFIndex>(msg<std::uint64_t>(dictionary, "count")); }
Id cf_dictionary_value(Id dictionary, Id key) { return msg(dictionary, "objectForKey:", key); }
bool cf_dictionary_value_if_present(Id dictionary, Id key, Id* out) {
    Id value = msg(dictionary, "objectForKey:", key);
    if (value == nullptr) return false;
    if (out != nullptr) *out = value;
    return true;
}
bool cf_dictionary_contains(Id dictionary, Id key) { return msg(dictionary, "objectForKey:", key) != nullptr; }
void cf_dictionary_set(Id dictionary, Id key, Id value) { msg<void>(dictionary, "setObject:forKey:", value, key); }
void cf_dictionary_add(Id dictionary, Id key, Id value) {
    if (!cf_dictionary_contains(dictionary, key)) cf_dictionary_set(dictionary, key, value);
}

// Keys and values in the same order, as many as CFDictionaryGetCount says.
void cf_dictionary_keys_values(Id dictionary, Id* keys, Id* values) {
    const auto* all = array_items(msg(dictionary, "allKeys"));
    if (all == nullptr) return;
    std::size_t i = 0;
    for (Id key : *all) {
        if (keys != nullptr) keys[i] = key;
        if (values != nullptr) values[i] = msg(dictionary, "objectForKey:", key);
        ++i;
    }
}

CFIndex cf_set_count(Id set) { return static_cast<CFIndex>(msg<std::uint64_t>(set, "count")); }
void cf_set_values(Id set, Id* out) {
    const auto* items = array_items(msg(set, "allObjects"));
    if (items != nullptr) std::copy(items->begin(), items->end(), out);
}

// ---- Data, numbers, UUIDs.

Id cf_data_create(void*, const void* bytes, CFIndex length) {
    return owned_new(cmsg(g_classes.data, "dataWithBytes:length:", bytes, static_cast<std::uint64_t>(length)));
}
Id cf_data_create_no_copy(void*, const void* bytes, CFIndex length, void* deallocator) {
    Id data = cf_data_create(nullptr, bytes, length);
    release_handed_buffer(deallocator, bytes);
    return data;
}
Id cf_data_create_copy(void*, Id data) { return data == nullptr ? nullptr : msg(data, "copy"); }
const std::uint8_t* cf_data_bytes(Id data) { return msg<const std::uint8_t*>(data, "bytes"); }
CFIndex cf_data_length(Id data) { return static_cast<CFIndex>(msg<std::uint64_t>(data, "length")); }
Id cf_data_create_mutable(void*, CFIndex capacity) {
    return owned_new(
        cmsg(g_classes.mutable_data, "dataWithCapacity:", static_cast<std::uint64_t>(std::max(capacity, 0L))));
}
void cf_data_get_bytes(Id data, CFRange range, std::uint8_t* buffer) {
    if (data == nullptr || buffer == nullptr || range.location < 0 || range.length <= 0 ||
        range.location + range.length > cf_data_length(data))
        return;
    std::memcpy(buffer, cf_data_bytes(data) + range.location, static_cast<std::size_t>(range.length));
}

Id cf_number_create(void*, CFIndex type, const void* value) {
    switch (type) {
    case 1:
    case 7: return number_integer(*static_cast<const std::int8_t*>(value));
    case 2:
    case 8: return number_integer(*static_cast<const std::int16_t*>(value));
    case 3:
    case 9: return number_integer(*static_cast<const std::int32_t*>(value));
    case 4:
    case 10:
    case 11:
    case 14:
    case 15: return number_integer(*static_cast<const std::int64_t*>(value));
    case 5:
    case 12: return number_double(*static_cast<const float*>(value));
    case 6:
    case 13:
    case 16: return number_double(*static_cast<const double*>(value));
    default: return nullptr;
    }
}
// The stored type, as CF names it: unsigned values move up to the next signed size.
CFIndex cf_number_type(Id number) {
    switch (msg<const char*>(number, "objCType")[0]) {
    case 'c': return 1;
    case 's':
    case 'C': return 2;
    case 'i':
    case 'S': return 3;
    case 'f': return 5;
    case 'd': return 6;
    default: return 4;
    }
}
bool cf_number_is_float(Id number) {
    const CFIndex type = cf_number_type(number);
    return type == 5 || type == 6;
}
bool cf_number_value(Id number, CFIndex type, void* out) {
    const bool floating =
        msg<const char*>(number, "objCType")[0] == 'd' || msg<const char*>(number, "objCType")[0] == 'f';
    const std::int64_t whole = msg<std::int64_t>(number, "longLongValue");
    const double real = msg<double>(number, "doubleValue");
    switch (type) {
    case 1:
    case 7:
        *static_cast<std::int8_t*>(out) = static_cast<std::int8_t>(whole);
        return !floating && whole == static_cast<std::int8_t>(whole);
    case 2:
    case 8:
        *static_cast<std::int16_t*>(out) = static_cast<std::int16_t>(whole);
        return !floating && whole == static_cast<std::int16_t>(whole);
    case 3:
    case 9:
        *static_cast<std::int32_t*>(out) = static_cast<std::int32_t>(whole);
        return !floating && whole == static_cast<std::int32_t>(whole);
    case 4:
    case 10:
    case 11:
    case 14:
    case 15: *static_cast<std::int64_t*>(out) = whole; return !floating || real == static_cast<double>(whole);
    case 5:
    case 12: *static_cast<float*>(out) = static_cast<float>(real); return true;
    case 6:
    case 13:
    case 16: *static_cast<double*>(out) = real; return true;
    default: return false;
    }
}
bool cf_boolean_value(Id boolean) { return boolean == true_object(); }

Id cf_uuid_create(void*) { return owned_new(cmsg(g_classes.uuid, "UUID")); }
Id cf_uuid_string(void*, Id uuid) { return owned_new(msg(uuid, "UUIDString")); }
Id cf_uuid_constant(void*, std::uint8_t b0, std::uint8_t b1, std::uint8_t b2, std::uint8_t b3, std::uint8_t b4,
                    std::uint8_t b5, std::uint8_t b6, std::uint8_t b7, std::uint8_t b8, std::uint8_t b9,
                    std::uint8_t b10, std::uint8_t b11, std::uint8_t b12, std::uint8_t b13, std::uint8_t b14,
                    std::uint8_t b15) {
    static std::mutex lock;
    static std::map<std::string, Id> cache;
    const std::uint8_t bytes[16] = {b0, b1, b2, b3, b4, b5, b6, b7, b8, b9, b10, b11, b12, b13, b14, b15};
    const std::string key(reinterpret_cast<const char*>(bytes), 16);
    const std::lock_guard guard(lock);
    Id& slot = cache[key];
    if (slot == nullptr) slot = msg(cmsg(g_classes.uuid, "alloc"), "initWithUUIDBytes:", bytes);
    return slot;
}

// CFUUIDBytes: sixteen bytes, passed and returned in two registers.
struct UuidBytes {
    std::uint8_t bytes[16];
};
Id cf_uuid_from_bytes(void*, UuidBytes bytes) {
    return msg(cmsg(g_classes.uuid, "alloc"), "initWithUUIDBytes:", bytes.bytes);
}
UuidBytes cf_uuid_bytes(Id uuid) {
    UuidBytes out{};
    if (uuid != nullptr) msg<void>(uuid, "getUUIDBytes:", out.bytes);
    return out;
}

// ---- URLs, bundles, preferences, locale, time zone.

Id cf_url_from_path(void*, Id path, CFIndex, bool is_directory) {
    return owned_new(cmsg(g_classes.url, "fileURLWithPath:isDirectory:", path, is_directory));
}
bool cf_url_representation(Id url, bool, char* buffer, CFIndex capacity) {
    Id path = msg(url, "path");
    if (path == nullptr) return false;
    const std::string text = utf8_of(path);
    if (static_cast<CFIndex>(text.size()) + 1 > capacity) return false;
    std::memcpy(buffer, text.c_str(), text.size() + 1);
    return true;
}

Id cf_url_absolute(Id url) { return url == nullptr ? nullptr : owned(msg(url, "absoluteURL")); }
// POSIX style only; Windows and HFS paths are not used on Linux.
Id cf_url_file_path(Id url, CFIndex) { return url == nullptr ? nullptr : owned(msg(url, "path")); }
Id cf_url_string(Id url) { return url == nullptr ? nullptr : msg(url, "relativeString"); }
Id cf_url_with_string(void*, Id text, Id base) {
    return text == nullptr ? nullptr : owned(cmsg(g_classes.url, "URLWithString:relativeToURL:", text, base));
}
Id cf_url_with_bytes(void*, const std::uint8_t* bytes, CFIndex size, std::uint32_t encoding, Id base) {
    Id text = cf_string_with_bytes(nullptr, bytes, size, encoding, false);
    if (text == nullptr) return nullptr;
    Id url = cf_url_with_string(nullptr, text, base);
    objc::release(text);
    return url;
}
Id cf_url_from_representation(void*, const char* buffer, CFIndex size, bool is_directory) {
    if (buffer == nullptr || size < 0) return nullptr;
    Id path = string_utf8(std::string_view(buffer, static_cast<std::size_t>(size)));
    return owned(cmsg(g_classes.url, "fileURLWithPath:isDirectory:", path, is_directory));
}
Id cf_url_deleting_last(void*, Id url) {
    return url == nullptr ? nullptr : owned(msg(url, "URLByDeletingLastPathComponent"));
}
// The value is the caller's to release, as Copy says.
bool cf_url_resource(Id url, Id key, Id* value, Id* error) {
    if (value != nullptr) *value = nullptr;
    if (url == nullptr || key == nullptr) return false;
    Id found = nullptr;
    if (!msg<bool>(url, "getResourceValue:forKey:error:", &found, key, error)) {
        // CF's error is the caller's to release; Foundation's was autoreleased.
        if (error != nullptr && *error != nullptr) *error = owned(*error);
        return false;
    }
    if (value != nullptr && found != nullptr) *value = owned(found);
    return true;
}
Id cf_url_resources(Id url, Id keys, Id* error) {
    if (url == nullptr || keys == nullptr) return nullptr;
    Id values = msg(url, "resourceValuesForKeys:error:", keys, error);
    if (values == nullptr && error != nullptr && *error != nullptr) *error = owned(*error);
    return values == nullptr ? nullptr : owned(values);
}

// A CFError is an NSError.
CFIndex cf_error_code(Id error) { return error == nullptr ? 0 : msg<CFIndex>(error, "code"); }
Id cf_error_domain(Id error) { return error == nullptr ? nullptr : msg(error, "domain"); }
Id cf_error_description(Id error) { return error == nullptr ? nullptr : owned(msg(error, "localizedDescription")); }

Id cf_bundle_main() { return cmsg(g_classes.bundle, "mainBundle"); }
Id cf_bundle_create(void*, Id url) {
    return url == nullptr ? nullptr : owned(cmsg(g_classes.bundle, "bundleWithURL:", url));
}
Id cf_bundle_identifier(Id bundle) { return msg(bundle, "bundleIdentifier"); }
Id cf_bundle_resources_url(Id bundle) { return owned(msg(bundle, "resourceURL")); }
Id cf_bundle_executable_url(Id bundle) { return owned(msg(bundle, "executableURL")); }
Id cf_bundle_frameworks_url(Id bundle) { return owned(msg(bundle, "privateFrameworksURL")); }
Id cf_bundle_url(Id bundle) { return owned(msg(bundle, "bundleURL")); }
Id cf_bundle_plugins_url(Id bundle) { return owned(msg(bundle, "builtInPlugInsURL")); }
Id cf_bundle_info_value(Id bundle, Id key) { return msg(bundle, "objectForInfoDictionaryKey:", key); }
Id cf_bundle_resource_url(Id bundle, Id name, Id type, Id directory) {
    Id path = msg(bundle, "pathForResource:ofType:inDirectory:", name, type, directory);
    return path == nullptr ? nullptr : owned(url_from_path(utf8_of(path)));
}
Id cf_bundle_info_for_url(Id url) {
    Id bundle = url == nullptr ? nullptr : cmsg(g_classes.bundle, "bundleWithURL:", url);
    if (bundle == nullptr) return nullptr;
    // No Info.plist reads as an empty dictionary; CF answers NULL for it.
    Id info = msg(bundle, "infoDictionary");
    return info == nullptr || msg<std::uint64_t>(info, "count") == 0 ? nullptr : owned(info);
}
Id cf_bundle_all() { return known_bundles(); }
Id cf_bundle_with_identifier(Id identifier) {
    if (identifier == nullptr) return nullptr;
    Id list = known_bundles();
    const auto count = msg<std::uint64_t>(list, "count");
    for (std::uint64_t i = 0; i < count; ++i) {
        Id bundle = msg(list, "objectAtIndex:", i);
        Id own = msg(bundle, "bundleIdentifier");
        if (own != nullptr && msg<bool>(own, "isEqualToString:", identifier)) return bundle;
    }
    return nullptr;
}
// From Contents/PkgInfo, else Info.plist's CFBundlePackageType and CFBundleSignature.
bool cf_bundle_package_info(Id url, std::uint32_t* type, std::uint32_t* creator) {
    if (url == nullptr) return false;
    const auto code = [](std::string_view text) {
        if (text.size() < 4) return std::uint32_t{0x3f3f3f3f};
        return std::uint32_t{static_cast<unsigned char>(text[0])} << 24 |
               std::uint32_t{static_cast<unsigned char>(text[1])} << 16 |
               std::uint32_t{static_cast<unsigned char>(text[2])} << 8 | static_cast<unsigned char>(text[3]);
    };
    const std::string root = utf8_of(msg(url, "path"));
    std::string kind, maker;
    if (std::ifstream file(root + "/Contents/PkgInfo"); file) {
        char bytes[8];
        if (file.read(bytes, sizeof bytes)) kind.assign(bytes, 4), maker.assign(bytes + 4, 4);
    }
    if (kind.empty()) {
        Id info = cf_bundle_info_for_url(url);
        if (info == nullptr) return false;
        Id package = msg(info, "objectForKey:", constant_string("CFBundlePackageType"));
        Id signature = msg(info, "objectForKey:", constant_string("CFBundleSignature"));
        if (package != nullptr) kind = utf8_of(package);
        if (signature != nullptr) maker = utf8_of(signature);
        objc::release(info);
        if (package == nullptr) return false;
    }
    if (type != nullptr) *type = code(kind);
    if (creator != nullptr) *creator = code(maker);
    return true;
}
std::uint32_t cf_bundle_version_number(Id bundle) {
    Id version = msg(bundle, "objectForInfoDictionaryKey:", constant_string("CFBundleVersion"));
    if (version == nullptr || !is_string(version)) return 0;
    unsigned major = 0, minor = 0, patch = 0;
    std::sscanf(utf8_pointer(version), "%u.%u.%u", &major, &minor, &patch);
    const auto bcd = [](unsigned v) { return (v / 10 % 10) << 4 | v % 10; };
    return bcd(major) << 24 | (minor % 10) << 20 | (patch % 10) << 16 | 0x8000;
}

Id cf_preferences_value(Id key, Id) { return cf_retain(user_defaults_object(key)); }
// One preference store for every application, user and host.
Id cf_preferences_copy(Id key, Id, Id, Id) { return cf_retain(user_defaults_object(key)); }
void cf_preferences_set(Id key, Id value, Id, Id, Id) {
    if (key != nullptr) user_defaults_set(key, value);
}
void cf_preferences_set_many(Id to_set, Id to_remove, Id, Id, Id) {
    if (to_set != nullptr) {
        if (const auto* keys = array_items(msg(to_set, "allKeys"))) {
            for (Id key : *keys) user_defaults_set(key, msg(to_set, "objectForKey:", key));
        }
    }
    if (const auto* keys = to_remove != nullptr ? array_items(to_remove) : nullptr) {
        for (Id key : *keys) user_defaults_set(key, nullptr);
    }
}
Id cf_preferences_keys(Id, Id, Id) {
    Id keys = user_defaults_keys();
    return keys == nullptr || msg<std::uint64_t>(keys, "count") == 0 ? nullptr : owned(keys);
}
bool cf_preferences_sync(Id, Id, Id) {
    user_defaults_save();
    return true;
}
bool cf_preferences_bool(Id key, Id, bool* valid) {
    Id value = user_defaults_object(key);
    if (valid != nullptr) *valid = value != nullptr;
    if (value == nullptr) return false;
    if (is_string(value)) {
        const std::string text = utf8_of(value);
        return text == "YES" || text == "yes" || text == "true" || text == "1";
    }
    return msg<bool>(value, "boolValue");
}

Id cf_system_version_dictionary() {
    return owned_new(dictionary_from(
        {{constant_string("ProductVersion"), constant_string("14.6.1")},
         {constant_string("ProductName"), constant_string("macOS")},
         {constant_string("ProductBuildVersion"), constant_string("23G93")}}));
}

Id cf_locale_system() { return cmsg(objc::class_named("NSLocale"), "systemLocale"); }
Id cf_locale_current() { return owned(cmsg(objc::class_named("NSLocale"), "currentLocale")); }
Id cf_locale_identifier(Id locale) {
    Id identifier = locale == nullptr ? nullptr : msg(locale, "localeIdentifier");
    return identifier == nullptr ? nullptr : constant_string(utf8_pointer(identifier));
}
// Get results are not the caller's: strings are kept for the process, one per text.
Id cf_locale_value(Id locale, Id key) {
    Id value = locale == nullptr ? nullptr : msg(locale, "objectForKey:", key);
    return value != nullptr && is_string(value) ? constant_string(utf8_pointer(value)) : value;
}
// Names the locale's own identifier, language or country; other values have no name here.
Id cf_locale_display_name(Id, Id, Id value) {
    if (value == nullptr || !is_string(value)) return nullptr;
    const std::string identifier = fnd::current_locale_identifier();
    const fnd::LocaleFacts& facts = fnd::locale_facts(identifier);
    const std::string text = utf8_of(value);
    const std::size_t underscore = identifier.find('_');
    std::string name;
    if (text == identifier)
        name = facts.language_name + (facts.territory_name.empty() ? "" : " (" + facts.territory_name + ")");
    else if (text == identifier.substr(0, underscore))
        name = facts.language_name;
    else if (underscore != std::string::npos && text == identifier.substr(underscore + 1))
        name = facts.territory_name;
    return name.empty() ? nullptr : owned_new(new_string_utf8(name));
}

// ---- Dates, calendars and formatters. An absolute time counts seconds from 2001-01-01 UTC.

constexpr double kSince1970 = 978307200.0;
double cf_absolute_now() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration<double>(now).count() - kSince1970;
}
Id cf_date_create(void*, double at) {
    return owned(cmsg(g_classes.date, "dateWithTimeIntervalSinceReferenceDate:", at));
}
double cf_date_time(Id date) { return date == nullptr ? 0 : msg<double>(date, "timeIntervalSinceReferenceDate"); }
Id cf_calendar_current() { return owned(cmsg(objc::class_named("NSCalendar"), "currentCalendar")); }
CFIndex cf_calendar_first_weekday(Id calendar) {
    return calendar == nullptr ? 1 : static_cast<CFIndex>(msg<std::uint64_t>(calendar, "firstWeekday"));
}

Id cf_date_formatter_create(void*, Id locale, CFIndex date_style, CFIndex time_style) {
    Id formatter = msg(cmsg(objc::class_named("NSDateFormatter"), "alloc"), "init");
    if (locale != nullptr) msg<void>(formatter, "setLocale:", locale);
    msg<void>(formatter, "setDateStyle:", static_cast<std::uint64_t>(date_style));
    msg<void>(formatter, "setTimeStyle:", static_cast<std::uint64_t>(time_style));
    return formatter;
}
Id cf_date_formatter_format(Id formatter) {
    Id format = formatter == nullptr ? nullptr : msg(formatter, "dateFormat");
    return format == nullptr ? nullptr : constant_string(utf8_pointer(format));
}
Id cf_date_formatter_string(void*, Id formatter, Id date) {
    Id text = msg(formatter, "stringFromDate:", date);
    return text == nullptr ? nullptr : owned(text);
}
Id cf_date_formatter_property(Id formatter, Id key) {
    static const std::map<std::string, const char*, std::less<>> kSelectors{
        {"kCFDateFormatterMonthSymbolsKey", "monthSymbols"},
        {"kCFDateFormatterShortMonthSymbolsKey", "shortMonthSymbols"},
        {"kCFDateFormatterStandaloneMonthSymbolsKey", "standaloneMonthSymbols"},
        {"kCFDateFormatterShortStandaloneMonthSymbolsKey", "shortStandaloneMonthSymbols"},
        {"kCFDateFormatterWeekdaySymbolsKey", "weekdaySymbols"},
        {"kCFDateFormatterShortWeekdaySymbolsKey", "shortWeekdaySymbols"},
        {"kCFDateFormatterAMSymbolKey", "AMSymbol"},
        {"kCFDateFormatterPMSymbolKey", "PMSymbol"}};
    if (formatter == nullptr || key == nullptr) return nullptr;
    const auto selector = kSelectors.find(utf8_of(key));
    return selector == kSelectors.end() ? nullptr : owned(msg(formatter, selector->second));
}

Id cf_number_formatter_create(void*, Id locale, CFIndex style) {
    Id formatter = msg(cmsg(objc::class_named("NSNumberFormatter"), "alloc"), "init");
    if (locale != nullptr) msg<void>(formatter, "setLocale:", locale);
    msg<void>(formatter, "setNumberStyle:", static_cast<std::uint64_t>(style));
    return formatter;
}
void cf_number_formatter_set(Id formatter, Id key, Id value) {
    if (formatter != nullptr && key != nullptr && utf8_of(key) == "kCFNumberFormatterCurrencySymbolKey")
        msg<void>(formatter, "setCurrencySymbol:", value);
}
Id cf_number_formatter_string(void*, Id formatter, Id number) {
    Id text = msg(formatter, "stringFromNumber:", number);
    return text == nullptr ? nullptr : owned(text);
}
Id cf_number_create(void*, CFIndex type, const void* value);
Id cf_number_formatter_value(void*, Id formatter, CFIndex type, const void* value) {
    Id number = cf_number_create(nullptr, type, value);
    if (number == nullptr) return nullptr;
    Id text = cf_number_formatter_string(nullptr, formatter, number);
    objc::release(number);
    return text;
}
Id cf_time_zone_default() { return owned(cmsg(objc::class_named("NSTimeZone"), "defaultTimeZone")); }
Id cf_time_zone_name(Id zone) { return owned(msg(zone, "name")); }

// ---- Notification center and allocators: no distributed notifications exist here.

Id cf_distributed_center() {
    static Id center = msg(cmsg(&objc::g_nsobject_class, "alloc"), "init");
    return center;
}
void cf_center_add(Id, const void*, void*, Id, const void*, CFIndex) {}
void cf_center_remove_all(Id, const void*) {}

struct AllocatorContext {
    CFIndex version;
    void* info;
    void* retain;
    void* release;
    void* describe;
    void* (*allocate)(CFIndex size, unsigned long hint, void* info);
    void* reallocate;
    void (*deallocate)(void* pointer, void* info);
    void* preferred_size;
};

Class g_allocator_class;

void allocator_dealloc(Id self, objc::Sel) {
    delete state<AllocatorContext>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

// An object, since clients CFRelease the allocators they create.
Id cf_allocator_create(void*, const AllocatorContext* context) {
    static std::once_flag once;
    std::call_once(once, [] {
        g_allocator_class = Builder("__NSCFAllocator", &objc::g_nsobject_class)
                                .ivar("_impl")
                                .method("dealloc", allocator_dealloc)
                                .finish();
    });
    Id allocator = make_instance(g_allocator_class);
    state_slot(allocator) = new AllocatorContext(context != nullptr ? *context : AllocatorContext{});
    return allocator;
}

// ---- Run loops.

Id cf_run_loop_current() { return runloop_current(); }
Id cf_run_loop_main() { return runloop_main(); }
std::int32_t cf_run_loop_run(Id mode, double seconds, bool return_after_source) {
    return runloop_run(runloop_current(), seconds, return_after_source, mode);
}
void cf_run_loop_stop(Id loop) { runloop_stop(loop); }
void cf_run_loop_wake(Id loop) { runloop_wake(loop); }
Id cf_run_loop_source_create(void*, CFIndex order, const void* context) {
    return runloop_source_create(order, context);
}
void cf_run_loop_add_source(Id loop, Id source, Id mode) { runloop_add_source(loop, source, mode); }
void cf_run_loop_source_signal(Id source) { runloop_signal_source(source); }
void cf_run_loop_remove_source(Id loop, Id source, Id mode) { runloop_remove_source(loop, source, mode); }
void cf_run_loop_source_invalidate(Id source) { runloop_source_invalidate(source); }
bool cf_run_loop_is_waiting(Id loop) { return runloop_is_waiting(loop); }

Id cf_run_loop_observer_create(void*, std::uint64_t activities, bool repeats, CFIndex order, void* callout,
                               const void* context) {
    return runloop_observer_create(activities, repeats, order, callout, context);
}
void cf_run_loop_add_observer(Id loop, Id observer, Id) { runloop_add_observer(loop, observer); }
bool cf_run_loop_contains_observer(Id loop, Id observer, Id) { return runloop_contains_observer(loop, observer); }
void cf_run_loop_observer_invalidate(Id observer) { runloop_observer_invalidate(observer); }

double cf_absolute_now();
Id cf_run_loop_timer_with_handler(void*, double fire_date, double interval, std::uint64_t, CFIndex, const void* block) {
    return runloop_timer_create(fire_date - cf_absolute_now(), interval, block);
}
struct TimerContext {
    CFIndex version;
    void* info;
    const void* (*retain)(const void*);
    void (*release)(const void*);
    void* copy_description;
};
struct TimerCallout {
    void (*callout)(Id, void*);
    void* info;
    void (*release)(const void*);
};
void timer_callout_fire(void* block, Id timer) {
    if (auto* c = static_cast<TimerCallout*>(host_block_context(block))) c->callout(timer, c->info);
}
void timer_callout_free(void* context) {
    auto* c = static_cast<TimerCallout*>(context);
    if (c->release != nullptr && c->info != nullptr) c->release(c->info);
    delete c;
}
Id cf_run_loop_timer_create(void*, double fire_date, double interval, std::uint64_t, CFIndex,
                            void (*callout)(Id, void*), const TimerContext* context) {
    if (callout == nullptr) return nullptr;
    auto* c = new TimerCallout{callout, nullptr, nullptr};
    if (context != nullptr) {
        c->info = context->retain != nullptr && context->info != nullptr
                      ? const_cast<void*>(context->retain(context->info))
                      : context->info;
        c->release = context->release;
    }
    void* block = make_host_block(reinterpret_cast<void*>(&timer_callout_fire), c, timer_callout_free);
    if (block == nullptr) {
        timer_callout_free(c);
        return nullptr;
    }
    Id timer = runloop_timer_create(fire_date - cf_absolute_now(), interval, block);
    block_release(block);
    return timer;
}
double cf_run_loop_timer_interval(Id timer) { return msg<double>(timer, "timeInterval"); }
void cf_run_loop_add_common_mode(Id loop, Id mode) { runloop_add_common_mode(loop, mode); }
void cf_run_loop_add_timer(Id loop, Id timer, Id mode) { runloop_add_timer(loop, timer, mode); }
void cf_run_loop_timer_invalidate(Id timer) { msg<void>(timer, "invalidate"); }
void cf_run_loop_timer_set_next(Id timer, double fire_date) {
    runloop_timer_set_next(timer, fire_date - cf_absolute_now());
}

// ---- Constants.

struct Callbacks {
    CFIndex version = 0;
    void* retain = nullptr;
    void* release = nullptr;
    void* describe = nullptr;
    void* equal = nullptr;
    void* hash = nullptr;
};

void* callback_retain(void*, Id value) { return cf_retain(value); }
void callback_release(void*, Id value) { cf_release(value); }
Id callback_describe(Id value) { return msg(value, "description"); }
bool callback_equal(Id a, Id b) { return equal(a, b); }
std::uint64_t callback_hash(Id value) { return cf_hash(value); }

// An array made with other callbacks holds plain pointers, which an
// NSMutableArray would try to retain.
struct ArrayCallbacks {
    CFIndex version;
    const void* (*retain)(const void* allocator, const void* value);
    void (*release)(const void* allocator, const void* value);
    void* describe;
    void* equal;
};

struct RawArray {
    ArrayCallbacks callbacks{};
    std::vector<const void*> items;
};

std::uint64_t raw_array_count(Id self, objc::Sel) { return state<RawArray>(self)->items.size(); }
const void* raw_array_at(Id self, objc::Sel, std::uint64_t index) {
    const auto& items = state<RawArray>(self)->items;
    return index < items.size() ? items[index] : nullptr;
}
void raw_array_add(Id self, objc::Sel, const void* value) {
    auto* array = state<RawArray>(self);
    array->items.push_back(array->callbacks.retain != nullptr ? array->callbacks.retain(nullptr, value) : value);
}
void raw_array_dealloc(Id self, objc::Sel) {
    if (auto* array = state<RawArray>(self)) {
        if (array->callbacks.release != nullptr) {
            for (const void* value : array->items) array->callbacks.release(nullptr, value);
        }
        delete array;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

Id cf_array_create_mutable(void*, CFIndex, const ArrayCallbacks* callbacks) {
    if (callbacks != nullptr &&
        reinterpret_cast<const void*>(callbacks->retain) == reinterpret_cast<const void*>(&callback_retain))
        return msg(cmsg(g_classes.mutable_array, "alloc"), "init");
    static std::once_flag once;
    std::call_once(once, [] {
        g_raw_array_class = Builder("__NSCFArray", &objc::g_nsobject_class)
                                .ivar("_impl")
                                .method("count", raw_array_count)
                                .method("objectAtIndex:", raw_array_at)
                                .method("addObject:", raw_array_add)
                                .method("dealloc", raw_array_dealloc)
                                .finish();
    });
    Id array = make_instance(g_raw_array_class);
    auto* raw = new RawArray;
    if (callbacks != nullptr) raw->callbacks = *callbacks;
    state_slot(array) = raw;
    return array;
}
void cf_array_append(Id array, const void* value) { msg<void>(array, "addObject:", value); }
bool cf_array_contains(Id array, CFRange range, Id value) {
    if (array == nullptr) return false;
    // Plain pointers compare with the array's own equal callback, or by address.
    using Equal = bool (*)(const void*, const void*);
    Equal raw_equal = nullptr;
    const bool raw = objc::class_of(array) == g_raw_array_class;
    if (raw) raw_equal = reinterpret_cast<Equal>(state<RawArray>(array)->callbacks.equal);
    for (CFIndex i = range.location; i < range.location + range.length; ++i) {
        Id item = cf_array_value_at(array, i);
        if (item == value) return true;
        if (item == nullptr || value == nullptr) continue;
        if (raw ? raw_equal != nullptr && raw_equal(item, value) : cf_equal(item, value)) return true;
    }
    return false;
}
void cf_array_append_array(Id array, Id other, CFRange range) {
    if (array == nullptr || other == nullptr) return;
    for (CFIndex i = range.location; i < range.location + range.length; ++i) {
        if (Id item = cf_array_value_at(other, i)) cf_array_append(array, item);
    }
}

Callbacks g_type_callbacks;
void* g_allocator_default = &g_type_callbacks;
void* g_allocator_null = &g_allocator_default;
double g_version_number = 2202.0;
double g_since_1970 = kSince1970;

std::map<std::string, Id>& cf_constants() {
    static std::map<std::string, Id> table;
    return table;
}
Id g_boolean_true, g_boolean_false, g_empty_array, g_empty_dictionary;

}  // namespace

void* cf_allocator_null() { return g_allocator_null; }

// The default and null allocators are plain addresses, not objects, so they are ruled out before the class test.
Id cf_client_allocator(void* allocator) {
    if (allocator == nullptr || allocator == g_allocator_default || allocator == g_allocator_null ||
        g_allocator_class == nullptr)
        return nullptr;
    const Id object = static_cast<Id>(allocator);
    return is_kind(object, g_allocator_class) ? object : nullptr;
}

void* cf_allocator_allocate(Id allocator, std::size_t size) {
    const auto* context = state<AllocatorContext>(allocator);
    return context->allocate != nullptr ? context->allocate(static_cast<CFIndex>(size), 0, context->info) : nullptr;
}

void cf_allocator_deallocate(Id allocator, void* pointer) {
    const auto* context = state<AllocatorContext>(allocator);
    if (context->deallocate != nullptr) context->deallocate(pointer, context->info);
}

loader::HostLibrary make_corefoundation() {
    ensure_foundation_defined();
    loader::HostLibrary library{std::string(kCoreFoundationInstallName)};
    define(library, "___CFConstantStringClassReference", g_classes.constant_string);

    // Foundation's classes are reachable through CoreFoundation too, as on macOS.
    for (const char* name : {"NSString",       "NSMutableString", "NSNumber",     "NSNull",
                             "NSDate",         "NSUUID",          "NSData",       "NSMutableData",
                             "NSArray",        "NSMutableArray",  "NSDictionary", "NSMutableDictionary",
                             "NSSet",          "NSMutableSet",    "NSOrderedSet", "NSMutableOrderedSet",
                             "NSInputStream",  "NSURL",           "NSLocale",     "NSTimeZone",
                             "NSUserDefaults", "NSRunLoop",       "NSTimer",      "NSBundle",
                             "NSException",    "NSError",         "NSInvocation"}) {
        objc::Class cls = objc::class_named(name);
        if (cls == nullptr) continue;
        define(library, std::string("_OBJC_CLASS_$_") + name, cls);
        define(library, std::string("_OBJC_METACLASS_$_") + name, cls->isa);
    }
    static void* exception_type = objc::make_ehtype(g_classes.exception);
    define(library, "_OBJC_EHTYPE_$_NSException", exception_type);

    g_type_callbacks = {
        0,
        reinterpret_cast<void*>(&callback_retain),
        reinterpret_cast<void*>(&callback_release),
        reinterpret_cast<void*>(&callback_describe),
        reinterpret_cast<void*>(&callback_equal),
        reinterpret_cast<void*>(&callback_hash)};
    static Callbacks array_callbacks = g_type_callbacks, key_callbacks = g_type_callbacks,
                     value_callbacks = g_type_callbacks;
    define(library, "_kCFTypeArrayCallBacks", &array_callbacks);
    define(library, "_kCFTypeDictionaryKeyCallBacks", &key_callbacks);
    define(library, "_kCFTypeDictionaryValueCallBacks", &value_callbacks);
    define(library, "_kCFAllocatorDefault", &g_allocator_default);
    define(library, "_kCFAllocatorSystemDefault", &g_allocator_default);
    define(library, "_kCFAllocatorNull", &g_allocator_null);
    define(library, "_kCFCoreFoundationVersionNumber", &g_version_number);

    g_boolean_true = true_object();
    g_boolean_false = false_object();
    g_empty_array = objc::retain(array_from({}));
    g_empty_dictionary = objc::retain(dictionary_from({}));
    define(library, "_kCFBooleanTrue", &g_boolean_true);
    define(library, "_kCFBooleanFalse", &g_boolean_false);
    define(library, "___NSArray0__", &g_empty_array);
    define(library, "___NSDictionary0__", &g_empty_dictionary);
    for (const auto& [symbol, text] : std::initializer_list<std::pair<const char*, const char*>>{
             {"__kCFSystemVersionProductVersionKey", "ProductVersion"},
             {"__kCFSystemVersionProductNameKey", "ProductName"},
             {"__kCFSystemVersionBuildVersionKey", "ProductBuildVersion"},
             {"__kCFSystemVersionProductVersionExtraKey", "ProductVersionExtra"},
             {"_kCFBundleNameKey", "CFBundleName"},
             {"_kCFBundleVersionKey", "CFBundleVersion"},
             {"_kCFRunLoopDefaultMode", "kCFRunLoopDefaultMode"},
             {"_NSDefaultRunLoopMode", "kCFRunLoopDefaultMode"},
             {"_NSRunLoopCommonModes", "kCFRunLoopCommonModes"},
             {"_kCFRunLoopCommonModes", "kCFRunLoopCommonModes"},
             {"_NSLocaleCountryCode", "kCFLocaleCountryCodeKey"},
             {"_kCFLocaleDecimalSeparator", "kCFLocaleDecimalSeparatorKey"},
             {"_kCFLocaleGroupingSeparator", "kCFLocaleGroupingSeparatorKey"},
             {"_kCFLocaleCurrencySymbol", "kCFLocaleCurrencySymbolKey"},
             {"_kCFLocaleCurrencyCode", "kCFLocaleCurrencyCodeKey"},
             {"_kCFLocaleMeasurementSystem", "kCFLocaleMeasurementSystemKey"},
             {"_kCFLocaleQuotationBeginDelimiterKey", "kCFLocaleQuotationBeginDelimiterKey"},
             {"_kCFLocaleQuotationEndDelimiterKey", "kCFLocaleQuotationEndDelimiterKey"},
             {"_kCFLocaleAlternateQuotationBeginDelimiterKey", "kCFLocaleAlternateQuotationBeginDelimiterKey"},
             {"_kCFLocaleAlternateQuotationEndDelimiterKey", "kCFLocaleAlternateQuotationEndDelimiterKey"},
             {"_kCFDateFormatterMonthSymbols", "kCFDateFormatterMonthSymbolsKey"},
             {"_kCFDateFormatterShortMonthSymbols", "kCFDateFormatterShortMonthSymbolsKey"},
             {"_kCFDateFormatterStandaloneMonthSymbols", "kCFDateFormatterStandaloneMonthSymbolsKey"},
             {"_kCFDateFormatterShortStandaloneMonthSymbols", "kCFDateFormatterShortStandaloneMonthSymbolsKey"},
             {"_kCFDateFormatterWeekdaySymbols", "kCFDateFormatterWeekdaySymbolsKey"},
             {"_kCFDateFormatterShortWeekdaySymbols", "kCFDateFormatterShortWeekdaySymbolsKey"},
             {"_kCFDateFormatterAMSymbol", "kCFDateFormatterAMSymbolKey"},
             {"_kCFDateFormatterPMSymbol", "kCFDateFormatterPMSymbolKey"},
             {"_kCFNumberFormatterCurrencySymbol", "kCFNumberFormatterCurrencySymbolKey"},
             {"_kCFPreferencesAnyApplication", "kCFPreferencesAnyApplication"},
             {"_kCFPreferencesAnyHost", "kCFPreferencesAnyHost"},
             {"_kCFPreferencesAnyUser", "kCFPreferencesAnyUser"},
             {"_kCFPreferencesCurrentHost", "kCFPreferencesCurrentHost"},
             {"_kCFPreferencesCurrentUser", "kCFPreferencesCurrentUser"},
             {"_NSURLVolumeAvailableCapacityForImportantUsageKey", "NSURLVolumeAvailableCapacityForImportantUsageKey"},
             // CF's URL keys are the same strings as Foundation's.
             {"_kCFURLNameKey", "NSURLNameKey"},
             {"_kCFURLLocalizedNameKey", "NSURLLocalizedNameKey"},
             {"_kCFURLIsHiddenKey", "NSURLIsHiddenKey"},
             {"_kCFURLIsPackageKey", "NSURLIsPackageKey"},
             {"_kCFURLIsAliasFileKey", "NSURLIsAliasFileKey"},
             {"_kCFURLVolumeURLKey", "NSURLVolumeURLKey"},
             {"_kCFURLVolumeTotalCapacityKey", "NSURLVolumeTotalCapacityKey"},
             {"_kCFURLVolumeAvailableCapacityKey", "NSURLVolumeAvailableCapacityKey"},
             {"_NSURLVolumeIdentifierKey", "NSURLVolumeIdentifierKey"},
             {"_NSURLContentTypeKey", "NSURLContentTypeKey"}}) {
        cf_constants()[symbol] = constant_string(text);
    }
    for (auto& [symbol, object] : cf_constants()) define(library, symbol, &object);

    define(library, "_CFRetain", &cf_retain);
    define(library, "_CFRelease", &cf_release);
    define(library, "_CFGetTypeID", &cf_type_id);
    define(library, "_CFHash", &cf_hash);
    define(library, "_CFAllocatorCreate", &cf_allocator_create);
    define(library, "_CFEqual", &cf_equal);
    define(library, "_CFCopyDescription", &cf_copy_description);
    define(library, "_CFCopyTypeIDDescription", &cf_copy_type_description);

    define(library, "_CFStringCreateWithCString", &cf_string_with_cstring);
    define(library, "_CFStringCreateWithBytes", &cf_string_with_bytes);
    define(library, "_CFStringCreateWithCharacters", &cf_string_with_characters);
    define(library, "_CFStringCreateMutableCopy", &cf_string_mutable_copy);
    define(library, "_CFStringGetLength", &cf_string_length);
    define(library, "_CFStringGetBytes", &cf_string_get_bytes);
    define(library, "_CFStringGetCString", &cf_string_get_cstring);
    define(library, "_CFStringGetCStringPtr", &cf_string_cstring_ptr);
    define(library, "_CFStringGetMaximumSizeForEncoding", &cf_string_max_size);
    define(library, "_CFStringGetSystemEncoding", &cf_string_system_encoding);
    define(library, "_CFStringCompare", &cf_string_compare);
    define(library, "_CFStringFindWithOptions", &cf_string_find);
    define(library, "_CFStringHasPrefix", &cf_string_has_prefix);
    define(library, "_CFStringHasSuffix", &cf_string_has_suffix);
    define(library, "_CFStringFindWithOptionsAndLocale", &cf_string_find_locale);
    define(library, "_CFStringGetCharactersPtr", &cf_string_characters_ptr);
    define(library, "_CFStringGetCharacters", &cf_string_get_characters);
    define(library, "_CFStringGetCharacterAtIndex", &cf_string_character_at);
    define(library, "_CFStringCreateWithCharactersNoCopy", &cf_string_with_characters_no_copy);
    define(library, "_CFStringCreateWithCStringNoCopy", &cf_string_with_cstring_no_copy);
    define(library, "_CFStringCreateWithFileSystemRepresentation", &cf_string_from_file_system);
    define(library, "_CFStringGetFileSystemRepresentation", &cf_string_file_system);
    define(library, "_CFStringGetMaximumSizeOfFileSystemRepresentation", &cf_string_file_system_size);
    define(library, "_CFStringGetRangeOfComposedCharactersAtIndex", &cf_string_composed_range);
    define(library, "_CFCharacterSetGetPredefined", &cf_character_set_predefined);
    define(library, "_CFCharacterSetIsCharacterMember", &cf_character_set_member);
    define(library, "_CFStringUppercase", &cf_string_uppercase);

    define(library, "_CFArrayCreate", &cf_array_create);
    define(library, "_CFArrayGetCount", &cf_array_count);
    define(library, "_CFArrayGetValueAtIndex", &cf_array_value_at);
    define(library, "_CFArrayApplyFunction", &cf_array_apply);
    define(library, "_CFArrayCreateMutable", &cf_array_create_mutable);
    define(library, "_CFArrayAppendValue", &cf_array_append);
    define(library, "_CFArrayContainsValue", &cf_array_contains);
    define(library, "_CFArrayAppendArray", &cf_array_append_array);
    define(library, "_CFDictionaryGetKeysAndValues", &cf_dictionary_keys_values);
    define(library, "_CFDictionaryCreate", &cf_dictionary_create);
    define(library, "_CFDictionaryCreateMutable", &cf_dictionary_create_mutable);
    define(library, "_CFDictionaryGetCount", &cf_dictionary_count);
    define(library, "_CFDictionaryGetValue", &cf_dictionary_value);
    define(library, "_CFDictionaryGetValueIfPresent", &cf_dictionary_value_if_present);
    define(library, "_CFDictionaryContainsKey", &cf_dictionary_contains);
    define(library, "_CFDictionarySetValue", &cf_dictionary_set);
    define(library, "_CFDictionaryAddValue", &cf_dictionary_add);
    define(library, "_CFSetGetCount", &cf_set_count);
    define(library, "_CFSetGetValues", &cf_set_values);

    define(library, "_CFDataCreate", &cf_data_create);
    define(library, "_CFDataCreateCopy", &cf_data_create_copy);
    define(library, "_CFDataCreateWithBytesNoCopy", &cf_data_create_no_copy);
    define(library, "_CFDataGetBytePtr", &cf_data_bytes);
    define(library, "_CFDataGetLength", &cf_data_length);
    define(library, "_CFDataCreateMutable", &cf_data_create_mutable);
    define(library, "_CFDataGetBytes", &cf_data_get_bytes);
    define(library, "_CFNumberCreate", &cf_number_create);
    define(library, "_CFNumberGetValue", &cf_number_value);
    define(library, "_CFBooleanGetValue", &cf_boolean_value);
    define(library, "_CFUUIDCreate", &cf_uuid_create);
    define(library, "_CFUUIDCreateString", &cf_uuid_string);
    define(library, "_CFUUIDGetConstantUUIDWithBytes", &cf_uuid_constant);
    define(library, "_CFUUIDCreateFromUUIDBytes", &cf_uuid_from_bytes);
    define(library, "_CFUUIDGetUUIDBytes", &cf_uuid_bytes);

    using Getter = unsigned long (*)();
    define<unsigned long()>(library, "_CFStringGetTypeID", static_cast<Getter>([] { return +kTypeString; }));
    define<unsigned long()>(library, "_CFArrayGetTypeID", static_cast<Getter>([] { return +kTypeArray; }));
    define<unsigned long()>(library, "_CFDictionaryGetTypeID", static_cast<Getter>([] { return +kTypeDictionary; }));
    define<unsigned long()>(library, "_CFSetGetTypeID", static_cast<Getter>([] { return +kTypeSet; }));
    define<unsigned long()>(library, "_CFBagGetTypeID", static_cast<Getter>([] { return +kTypeBag; }));
    define<unsigned long()>(library, "_CFDataGetTypeID", static_cast<Getter>([] { return +kTypeData; }));
    define<unsigned long()>(library, "_CFNumberGetTypeID", static_cast<Getter>([] { return +kTypeNumber; }));
    define<unsigned long()>(library, "_CFBooleanGetTypeID", static_cast<Getter>([] { return +kTypeBoolean; }));
    define<unsigned long()>(library, "_CFNullGetTypeID", static_cast<Getter>([] { return +kTypeNull; }));
    define<unsigned long()>(library, "_CFDateGetTypeID", static_cast<Getter>([] { return +kTypeDate; }));
    define<unsigned long()>(library, "_CFUUIDGetTypeID", static_cast<Getter>([] { return +kTypeUuid; }));
    define<unsigned long()>(library, "_CFURLGetTypeID", static_cast<Getter>([] { return +kTypeUrl; }));

    define(library, "_CFURLCreateWithFileSystemPath", &cf_url_from_path);
    define(library, "_CFURLGetFileSystemRepresentation", &cf_url_representation);
    define(library, "_CFURLCopyAbsoluteURL", &cf_url_absolute);
    define(library, "_CFURLCopyFileSystemPath", &cf_url_file_path);
    define(library, "_CFURLGetString", &cf_url_string);
    define(library, "_CFURLCreateWithString", &cf_url_with_string);
    define(library, "_CFURLCreateWithBytes", &cf_url_with_bytes);
    define(library, "_CFURLCreateFromFileSystemRepresentation", &cf_url_from_representation);
    define(library, "_CFURLCreateCopyDeletingLastPathComponent", &cf_url_deleting_last);
    define(library, "_CFURLCopyResourcePropertyForKey", &cf_url_resource);
    define(library, "_CFURLCopyResourcePropertiesForKeys", &cf_url_resources);
    define(library, "_CFErrorGetCode", &cf_error_code);
    define(library, "_CFErrorGetDomain", &cf_error_domain);
    define(library, "_CFErrorCopyDescription", &cf_error_description);
    define(library, "_CFBundleGetMainBundle", &cf_bundle_main);
    define(library, "_CFBundleCreate", &cf_bundle_create);
    define(library, "_CFBundleGetIdentifier", &cf_bundle_identifier);
    define(library, "_CFBundleCopyResourcesDirectoryURL", &cf_bundle_resources_url);
    define(library, "_CFBundleCopyExecutableURL", &cf_bundle_executable_url);
    define(library, "_CFBundleCopyPrivateFrameworksURL", &cf_bundle_frameworks_url);
    define(library, "_CFBundleGetVersionNumber", &cf_bundle_version_number);
    define(library, "_CFBundleCopyBundleURL", &cf_bundle_url);
    define(library, "_CFBundleCopyBuiltInPlugInsURL", &cf_bundle_plugins_url);
    define(library, "_CFBundleGetValueForInfoDictionaryKey", &cf_bundle_info_value);
    define(library, "_CFBundleCopyResourceURL", &cf_bundle_resource_url);
    define(library, "_CFBundleCopyInfoDictionaryForURL", &cf_bundle_info_for_url);
    define(library, "_CFBundleGetAllBundles", &cf_bundle_all);
    define(library, "_CFBundleGetBundleWithIdentifier", &cf_bundle_with_identifier);
    define(library, "_CFBundleGetPackageInfoInDirectory", &cf_bundle_package_info);
    define(library, "_CFPreferencesCopyAppValue", &cf_preferences_value);
    define(library, "_CFPreferencesGetAppBooleanValue", &cf_preferences_bool);
    define(library, "_CFLocaleGetSystem", &cf_locale_system);
    define(library, "_CFLocaleCopyCurrent", &cf_locale_current);
    define(library, "_CFLocaleGetIdentifier", &cf_locale_identifier);
    define(library, "_CFLocaleGetValue", &cf_locale_value);
    define(library, "_CFLocaleCopyDisplayNameForPropertyValue", &cf_locale_display_name);
    define(library, "_kCFAbsoluteTimeIntervalSince1970", &g_since_1970);
    define(library, "_CFAbsoluteTimeGetCurrent", &cf_absolute_now);
    define(library, "_CFDateCreate", &cf_date_create);
    define(library, "_CFDateGetAbsoluteTime", &cf_date_time);
    define(library, "_CFCalendarCopyCurrent", &cf_calendar_current);
    define(library, "_CFCalendarGetFirstWeekday", &cf_calendar_first_weekday);
    define(library, "_CFDateFormatterCreate", &cf_date_formatter_create);
    define(library, "_CFDateFormatterGetFormat", &cf_date_formatter_format);
    define(library, "_CFDateFormatterCreateStringWithDate", &cf_date_formatter_string);
    define(library, "_CFDateFormatterCopyProperty", &cf_date_formatter_property);
    define(library, "_CFNumberFormatterCreate", &cf_number_formatter_create);
    define(library, "_CFNumberFormatterSetProperty", &cf_number_formatter_set);
    define(library, "_CFNumberFormatterCreateStringWithNumber", &cf_number_formatter_string);
    define(library, "_CFNumberFormatterCreateStringWithValue", &cf_number_formatter_value);
    define(library, "_CFNumberGetType", &cf_number_type);
    define(library, "_CFNumberIsFloatType", &cf_number_is_float);
    define(library, "_CFPreferencesCopyValue", &cf_preferences_copy);
    define(library, "_CFPreferencesSetValue", &cf_preferences_set);
    define(library, "_CFPreferencesSetMultiple", &cf_preferences_set_many);
    define(library, "_CFPreferencesCopyKeyList", &cf_preferences_keys);
    define(library, "_CFPreferencesSynchronize", &cf_preferences_sync);
    define(library, "__CFCopySystemVersionDictionary", &cf_system_version_dictionary);
    define(library, "_CFTimeZoneCopyDefault", &cf_time_zone_default);
    define(library, "_CFTimeZoneGetName", &cf_time_zone_name);
    define(library, "_CFNotificationCenterGetDistributedCenter", &cf_distributed_center);
    define(library, "_CFNotificationCenterAddObserver", &cf_center_add);
    define(library, "_CFNotificationCenterRemoveEveryObserver", &cf_center_remove_all);

    define(library, "_CFRunLoopGetCurrent", &cf_run_loop_current);
    define(library, "_CFRunLoopGetMain", &cf_run_loop_main);
    define(library, "_CFRunLoopRunInMode", &cf_run_loop_run);
    define(library, "_CFRunLoopStop", &cf_run_loop_stop);
    define(library, "_CFRunLoopWakeUp", &cf_run_loop_wake);
    define(library, "_CFRunLoopSourceCreate", &cf_run_loop_source_create);
    define(library, "_CFRunLoopAddSource", &cf_run_loop_add_source);
    define(library, "_CFRunLoopSourceSignal", &cf_run_loop_source_signal);
    define(library, "_CFRunLoopRemoveSource", &cf_run_loop_remove_source);
    define(library, "_CFRunLoopSourceInvalidate", &cf_run_loop_source_invalidate);
    define(library, "_CFRunLoopIsWaiting", &cf_run_loop_is_waiting);
    define(library, "_CFRunLoopObserverCreate", &cf_run_loop_observer_create);
    define(library, "_CFRunLoopAddObserver", &cf_run_loop_add_observer);
    define(library, "_CFRunLoopContainsObserver", &cf_run_loop_contains_observer);
    define(library, "_CFRunLoopObserverInvalidate", &cf_run_loop_observer_invalidate);
    define(library, "_CFRunLoopTimerCreateWithHandler", &cf_run_loop_timer_with_handler);
    define(library, "_CFRunLoopAddTimer", &cf_run_loop_add_timer);
    define(library, "_CFRunLoopTimerCreate", &cf_run_loop_timer_create);
    define(library, "_CFRunLoopTimerGetInterval", &cf_run_loop_timer_interval);
    define(library, "_CFRunLoopAddCommonMode", &cf_run_loop_add_common_mode);
    define(library, "_CFRunLoopTimerInvalidate", &cf_run_loop_timer_invalidate);
    define(library, "_CFRunLoopTimerSetNextFireDate", &cf_run_loop_timer_set_next);

    register_cf_socket(library);
    register_cf_property_list(library);
    register_cf_attributed_string(library);
    register_cf_volumes(library);
    return library;
}

}  // namespace nightcap::darwin
