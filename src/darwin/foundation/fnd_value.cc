// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSNumber (small integers and booleans are tagged pointers), NSNull,
// NSDate and NSUUID.

#include <sys/random.h>

#include <chrono>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>
#include <vector>

#include "fnd_string.h"
#include "objc/objc_call.h"

namespace nightcap::darwin::fnd {
namespace {

constexpr std::size_t kNumberTag = 3;
constexpr std::int64_t kTagMin = -(std::int64_t{1} << 55), kTagMax = (std::int64_t{1} << 55) - 1;
enum Kind : int { kInt = 0, kBool = 1, kUInt = 2, kDouble = 3 };

struct Num {
    int kind = kInt;
    std::int64_t i = 0;
    std::uint64_t u = 0;
    double d = 0;
};

Num read_number(Id self) {
    if (objc::is_tagged(self)) {
        const std::uint64_t payload = objc::tagged_payload(self);
        Num n;
        n.kind = static_cast<int>(payload & 0xf);
        n.i = static_cast<std::int64_t>(payload << 4) >> 8;
        n.u = static_cast<std::uint64_t>(n.i);
        n.d = static_cast<double>(n.i);
        return n;
    }
    return *state<Num>(self);
}

double as_double(const Num& n) {
    return n.kind == kDouble ? n.d : n.kind == kUInt ? static_cast<double>(n.u) : static_cast<double>(n.i);
}
std::int64_t as_int(const Num& n) {
    return n.kind == kDouble ? static_cast<std::int64_t>(n.d) : n.kind == kUInt ? static_cast<std::int64_t>(n.u) : n.i;
}

Id make_number(Num n) {
    if ((n.kind == kInt || n.kind == kBool) && n.i >= kTagMin && n.i <= kTagMax) {
        const std::uint64_t payload = ((static_cast<std::uint64_t>(n.i) & ((std::uint64_t{1} << 56) - 1)) << 4) |
                                      static_cast<std::uint64_t>(n.kind);
        return objc::tagged_make(kNumberTag, payload);
    }
    Id self = make_instance(g_classes.number);
    state_slot(self) = new Num(n);
    return self;
}

Num from_int(std::int64_t v) { return {kInt, v, static_cast<std::uint64_t>(v), static_cast<double>(v)}; }
Num from_uint(std::uint64_t v) {
    return v <= static_cast<std::uint64_t>(INT64_MAX)
               ? from_int(static_cast<std::int64_t>(v))
               : Num{kUInt, static_cast<std::int64_t>(v), v, static_cast<double>(v)};
}
Num from_double(double v) { return {kDouble, static_cast<std::int64_t>(v), static_cast<std::uint64_t>(v), v}; }
Num from_bool(bool v) { return {kBool, v ? 1 : 0, v ? 1u : 0u, v ? 1.0 : 0.0}; }

template <typename T>
Id number_make_int(Class, Sel, T v) {
    return keep(make_number(from_int(static_cast<std::int64_t>(v))));
}
template <typename T>
Id number_make_uint(Class, Sel, T v) {
    return keep(make_number(from_uint(static_cast<std::uint64_t>(v))));
}
Id number_make_float(Class, Sel, float v) { return keep(make_number(from_double(static_cast<double>(v)))); }
Id number_make_double(Class, Sel, double v) { return keep(make_number(from_double(v))); }
Id number_make_bool(Class, Sel, bool v) { return keep(make_number(from_bool(v))); }

template <typename T>
Id number_init_int(Id self, Sel, T v) {
    objc::release(self);
    return make_number(from_int(static_cast<std::int64_t>(v)));
}
template <typename T>
Id number_init_uint(Id self, Sel, T v) {
    objc::release(self);
    return make_number(from_uint(static_cast<std::uint64_t>(v)));
}
Id number_init_float(Id self, Sel, float v) {
    objc::release(self);
    return make_number(from_double(static_cast<double>(v)));
}
Id number_init_double(Id self, Sel, double v) {
    objc::release(self);
    return make_number(from_double(v));
}
Id number_init_bool(Id self, Sel, bool v) {
    objc::release(self);
    return make_number(from_bool(v));
}
void number_dealloc(Id self, Sel) {
    delete state<Num>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

template <typename T>
T number_get(Id self, Sel) {
    return static_cast<T>(as_int(read_number(self)));
}
double number_double(Id self, Sel) { return as_double(read_number(self)); }
float number_float(Id self, Sel) { return static_cast<float>(as_double(read_number(self))); }
bool number_bool(Id self, Sel) {
    const Num n = read_number(self);
    return n.kind == kDouble ? n.d != 0 : n.i != 0 || n.u != 0;
}
std::uint64_t number_unsigned(Id self, Sel) {
    const Num n = read_number(self);
    return n.kind == kUInt ? n.u : static_cast<std::uint64_t>(as_int(n));
}

std::string number_text(const Num& n) {
    char buffer[64];
    if (n.kind == kDouble)
        std::snprintf(buffer, sizeof buffer, "%g", n.d);
    else if (n.kind == kUInt)
        std::snprintf(buffer, sizeof buffer, "%llu", static_cast<unsigned long long>(n.u));
    else
        std::snprintf(buffer, sizeof buffer, "%lld", static_cast<long long>(n.i));
    return buffer;
}
Id number_description(Id self, Sel) { return string_utf8(number_text(read_number(self))); }

std::int64_t compare_numbers(const Num& a, const Num& b) {
    if (a.kind == kDouble || b.kind == kDouble) {
        const double x = as_double(a), y = as_double(b);
        return x < y ? -1 : x > y ? 1 : 0;
    }
    if (a.kind == kUInt || b.kind == kUInt) {
        if (a.kind != kUInt)
            return a.i < 0 ? -1
                           : (static_cast<std::uint64_t>(a.i) < b.u   ? -1
                              : static_cast<std::uint64_t>(a.i) > b.u ? 1
                                                                      : 0);
        if (b.kind != kUInt)
            return b.i < 0 ? 1
                           : (a.u < static_cast<std::uint64_t>(b.i)   ? -1
                              : a.u > static_cast<std::uint64_t>(b.i) ? 1
                                                                      : 0);
        return a.u < b.u ? -1 : a.u > b.u ? 1 : 0;
    }
    return a.i < b.i ? -1 : a.i > b.i ? 1 : 0;
}
bool is_number(Id object) { return object != nullptr && is_kind(object, g_classes.number); }
std::int64_t number_compare(Id self, Sel, Id other) { return compare_numbers(read_number(self), read_number(other)); }
bool number_equal_to(Id self, Sel, Id other) {
    return is_number(other) && compare_numbers(read_number(self), read_number(other)) == 0;
}
std::uint64_t number_hash(Id self, Sel) {
    const Num n = read_number(self);
    return n.kind == kDouble ? std::hash<double>{}(n.d) : static_cast<std::uint64_t>(n.i);
}
const char* number_type(Id self, Sel) {
    switch (read_number(self).kind) {
    case kDouble: return "d";
    case kBool: return "c";
    case kUInt: return "Q";
    default: return "q";
    }
}
Id number_copy(Id self, Sel, void*) { return objc::retain(self); }

// NSNull.

Id null_instance(Class, Sel) {
    static Id instance = make_instance(g_classes.null);
    return instance;
}
Id null_description(Id, Sel) { return string_utf8("<null>"); }
Id null_copy(Id self, Sel, void*) { return self; }

// NSDate: seconds since 2001-01-01, as a double in the state slot.

constexpr double kReferenceToUnix = 978307200.0;

double now_reference() {
    const auto since = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration<double>(since).count() - kReferenceToUnix;
}
double date_value(Id date) { return state<double>(date) != nullptr ? *state<double>(date) : 0; }
Id date_with(Class cls, double seconds) {
    Id self = make_instance(cls);
    state_slot(self) = new double(seconds);
    return self;
}
Id date_now(Class cls, Sel) { return keep(date_with(cls, now_reference())); }
Id date_since_now(Class cls, Sel, double offset) { return keep(date_with(cls, now_reference() + offset)); }
Id date_since_1970(Class cls, Sel, double seconds) { return keep(date_with(cls, seconds - kReferenceToUnix)); }
Id date_since_reference(Class cls, Sel, double seconds) { return keep(date_with(cls, seconds)); }
Id date_far_future(Class cls, Sel) { return keep(date_with(cls, 63113904000.0)); }
Id date_far_past(Class cls, Sel) { return keep(date_with(cls, -63114076800.0)); }
Id date_init(Id self, Sel) {
    state_slot(self) = new double(now_reference());
    return self;
}
Id date_init_since_now(Id self, Sel, double offset) {
    state_slot(self) = new double(now_reference() + offset);
    return self;
}
void date_dealloc(Id self, Sel) {
    delete state<double>(self);
    objc::instance_dispose(self);
}
double date_since_now_get(Id self, Sel) { return date_value(self) - now_reference(); }
double date_unix(Id self, Sel) { return date_value(self) + kReferenceToUnix; }
double date_reference(Id self, Sel) { return date_value(self); }
double date_since_date(Id self, Sel, Id other) { return date_value(self) - date_value(other); }
Id date_adding(Id self, Sel, double seconds) { return keep(date_with(g_classes.date, date_value(self) + seconds)); }
std::int64_t date_compare(Id self, Sel, Id other) {
    const double a = date_value(self), b = date_value(other);
    return a < b ? -1 : a > b ? 1 : 0;
}
bool date_is_equal(Id self, Sel, Id other) {
    return other != nullptr && is_kind(other, g_classes.date) && date_value(self) == date_value(other);
}
std::uint64_t date_hash(Id self, Sel) { return std::hash<double>{}(date_value(self)); }
Id date_earlier(Id self, Sel, Id other) { return date_value(self) <= date_value(other) ? self : other; }
Id date_later(Id self, Sel, Id other) { return date_value(self) >= date_value(other) ? self : other; }
Id date_description(Id self, Sel) {
    const std::time_t t = static_cast<std::time_t>(date_value(self) + kReferenceToUnix);
    std::tm utc{};
    gmtime_r(&t, &utc);
    char text[64];
    std::strftime(text, sizeof text, "%Y-%m-%d %H:%M:%S +0000", &utc);
    return string_utf8(text);
}
Id date_copy(Id self, Sel, void*) { return objc::retain(self); }

// NSUUID: sixteen bytes in the state slot.

Id uuid_init(Id self, Sel) {
    auto* storage = new std::uint8_t[16];
    if (getrandom(storage, 16, 0) != 16) std::memset(storage, 0, 16);
    storage[6] = static_cast<std::uint8_t>((storage[6] & 0x0f) | 0x40);
    storage[8] = static_cast<std::uint8_t>((storage[8] & 0x3f) | 0x80);
    state_slot(self) = storage;
    return self;
}
Id uuid_make(Class cls, Sel) { return keep(uuid_init(make_instance(cls), nullptr)); }
Id uuid_init_string(Id self, Sel, Id text) {
    const std::string s = utf8_of(text);
    std::uint8_t bytes[16];
    std::size_t n = 0;
    for (std::size_t i = 0; i < s.size() && n < 16; ++i) {
        if (s[i] == '-') continue;
        if (i + 1 >= s.size() || std::isxdigit(static_cast<unsigned char>(s[i])) == 0 ||
            std::isxdigit(static_cast<unsigned char>(s[i + 1])) == 0) {
            objc::release(self);
            return nullptr;
        }
        bytes[n++] = static_cast<std::uint8_t>(std::stoi(s.substr(i, 2), nullptr, 16));
        ++i;
    }
    if (n != 16) {
        objc::release(self);
        return nullptr;
    }
    std::memcpy(state_slot(self) = new std::uint8_t[16], bytes, 16);
    return self;
}
Id uuid_init_bytes(Id self, Sel, const std::uint8_t* bytes) {
    std::memcpy(state_slot(self) = new std::uint8_t[16], bytes, 16);
    return self;
}
void uuid_get(Id self, Sel, std::uint8_t* out) { std::memcpy(out, state<std::uint8_t>(self), 16); }
std::string uuid_text(Id self) {
    const auto* b = state<std::uint8_t>(self);
    char text[40];
    std::snprintf(text, sizeof text, "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X", b[0], b[1],
                  b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return text;
}
Id uuid_string(Id self, Sel) { return string_utf8(uuid_text(self)); }
bool uuid_is_equal(Id self, Sel, Id other) {
    return other != nullptr && is_kind(other, g_classes.uuid) &&
           std::memcmp(state<std::uint8_t>(self), state<std::uint8_t>(other), 16) == 0;
}
std::uint64_t uuid_hash(Id self, Sel) {
    std::uint64_t h;
    std::memcpy(&h, state<std::uint8_t>(self), 8);
    return h;
}
void uuid_dealloc(Id self, Sel) {
    delete[] state<std::uint8_t>(self);
    objc::instance_dispose(self);
}
Id uuid_copy(Id self, Sel, void*) { return objc::retain(self); }

// NSValue: a value's bytes and its Objective-C type encoding.
struct ValueState {
    std::string type;
    std::vector<std::uint8_t> bytes;
};
struct ValuePoint {
    double x, y;
};
struct ValueSize {
    double width, height;
};
struct ValueRect {
    ValuePoint origin;
    ValueSize size;
};
}  // namespace
template <>
struct Enc<ValuePoint> {
    static constexpr const char* code = "{CGPoint=dd}";
    static constexpr std::size_t size = sizeof(ValuePoint);
};
template <>
struct Enc<ValueSize> {
    static constexpr const char* code = "{CGSize=dd}";
    static constexpr std::size_t size = sizeof(ValueSize);
};
template <>
struct Enc<ValueRect> {
    static constexpr const char* code = "{CGRect={CGPoint=dd}{CGSize=dd}}";
    static constexpr std::size_t size = sizeof(ValueRect);
};
namespace {

constexpr const char* kPointType = "{CGPoint=dd}";
constexpr const char* kSizeType = "{CGSize=dd}";
constexpr const char* kRectType = "{CGRect={CGPoint=dd}{CGSize=dd}}";
constexpr const char* kRangeType = "{_NSRange=QQ}";

Id value_new(Class cls, const char* type, const void* bytes, std::size_t size) {
    Id self = make_instance(cls);
    const auto* first = static_cast<const std::uint8_t*>(bytes);
    state_slot(self) = new ValueState{type != nullptr ? type : "", std::vector<std::uint8_t>(first, first + size)};
    return self;
}
ValueState& value_of(Id self) { return *state<ValueState>(self); }
template <typename T>
T value_as(Id self) {
    T out{};
    const ValueState& v = value_of(self);
    std::memcpy(&out, v.bytes.data(), std::min(sizeof out, v.bytes.size()));
    return out;
}
Id value_with_point(Class cls, Sel, ValuePoint p) { return keep(value_new(cls, kPointType, &p, sizeof p)); }
Id value_with_size(Class cls, Sel, ValueSize s) { return keep(value_new(cls, kSizeType, &s, sizeof s)); }
Id value_with_rect(Class cls, Sel, ValueRect r) { return keep(value_new(cls, kRectType, &r, sizeof r)); }
Id value_with_range(Class cls, Sel, NSRange r) { return keep(value_new(cls, kRangeType, &r, sizeof r)); }
Id value_with_pointer(Class cls, Sel, const void* p) { return keep(value_new(cls, "^v", &p, sizeof p)); }
Id value_with_object(Class cls, Sel, Id object) { return keep(value_new(cls, "@", &object, sizeof object)); }
// Sized from the encoding; one the parser can't read keeps a pointer's width.
std::size_t encoded_size(const char* type) {
    objc::Signature signature;
    if (objc::parse_signature(type, signature) && signature.args.empty() && signature.ret.size > 0)
        return signature.ret.size;
    return sizeof(void*);
}
Id value_with_bytes(Class cls, Sel, const void* bytes, const char* type) {
    return keep(value_new(cls, type, bytes, bytes != nullptr && type != nullptr ? encoded_size(type) : 0));
}
Id value_init_bytes(Id self, Sel, const void* bytes, const char* type) {
    const std::size_t size = bytes != nullptr && type != nullptr ? encoded_size(type) : 0;
    const auto* first = static_cast<const std::uint8_t*>(bytes);
    state_slot(self) = new ValueState{type != nullptr ? type : "", std::vector<std::uint8_t>(first, first + size)};
    return self;
}
ValuePoint value_point(Id self, Sel) { return value_as<ValuePoint>(self); }
ValueSize value_size(Id self, Sel) { return value_as<ValueSize>(self); }
ValueRect value_rect(Id self, Sel) { return value_as<ValueRect>(self); }
NSRange value_range(Id self, Sel) { return value_as<NSRange>(self); }
void* value_pointer(Id self, Sel) { return value_as<void*>(self); }
Id value_object(Id self, Sel) { return value_as<Id>(self); }
const char* value_type(Id self, Sel) { return value_of(self).type.c_str(); }
void value_get(Id self, Sel, void* out) {
    const ValueState& v = value_of(self);
    if (out != nullptr) std::memcpy(out, v.bytes.data(), v.bytes.size());
}
void value_get_sized(Id self, Sel, void* out, std::uint64_t size) {
    const ValueState& v = value_of(self);
    if (out != nullptr) std::memcpy(out, v.bytes.data(), std::min<std::size_t>(size, v.bytes.size()));
}
bool value_is_equal(Id self, Sel, Id other) {
    if (other == self) return true;
    if (other == nullptr || objc::class_of(other) != objc::class_of(self)) return false;
    return value_of(self).type == value_of(other).type && value_of(self).bytes == value_of(other).bytes;
}
std::uint64_t value_hash(Id self, Sel) {
    const ValueState& v = value_of(self);
    return std::hash<std::string_view>{}(
        std::string_view(reinterpret_cast<const char*>(v.bytes.data()), v.bytes.size()));
}
Id value_copy(Id self, Sel, void*) { return objc::retain(self); }
void value_dealloc(Id self, Sel) {
    delete state<ValueState>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

}  // namespace

Id number_integer(std::int64_t value) { return make_number(from_int(value)); }
Id number_double(double value) { return make_number(from_double(value)); }
Id number_bool(bool value) { return make_number(from_bool(value)); }
Id boolean_object(bool value) {
    static Id yes = number_bool(true);
    static Id no = number_bool(false);
    return value ? yes : no;
}

void define_values() {
    Class root = &objc::g_nsobject_class;
    Builder number("NSNumber", root);
    number.ivar("_impl")
        .cmethod("numberWithChar:", number_make_int<signed char>)
        .cmethod("numberWithShort:", number_make_int<short>)
        .cmethod("numberWithInt:", number_make_int<int>)
        .cmethod("numberWithInteger:", number_make_int<long>)
        .cmethod("numberWithLong:", number_make_int<long>)
        .cmethod("numberWithLongLong:", number_make_int<long long>)
        .cmethod("numberWithUnsignedChar:", number_make_uint<unsigned char>)
        .cmethod("numberWithUnsignedShort:", number_make_uint<unsigned short>)
        .cmethod("numberWithUnsignedInt:", number_make_uint<unsigned>)
        .cmethod("numberWithUnsignedInteger:", number_make_uint<unsigned long>)
        .cmethod("numberWithUnsignedLong:", number_make_uint<unsigned long>)
        .cmethod("numberWithUnsignedLongLong:", number_make_uint<unsigned long long>)
        .cmethod("numberWithFloat:", number_make_float)
        .cmethod("numberWithDouble:", number_make_double)
        .cmethod("numberWithBool:", number_make_bool)
        .method("initWithChar:", number_init_int<signed char>)
        .method("initWithShort:", number_init_int<short>)
        .method("initWithInt:", number_init_int<int>)
        .method("initWithInteger:", number_init_int<long>)
        .method("initWithLong:", number_init_int<long>)
        .method("initWithLongLong:", number_init_int<long long>)
        .method("initWithUnsignedInt:", number_init_uint<unsigned>)
        .method("initWithUnsignedInteger:", number_init_uint<unsigned long>)
        .method("initWithUnsignedLong:", number_init_uint<unsigned long>)
        .method("initWithUnsignedLongLong:", number_init_uint<unsigned long long>)
        .method("initWithFloat:", number_init_float)
        .method("initWithDouble:", number_init_double)
        .method("initWithBool:", number_init_bool)
        .method("charValue", number_get<signed char>)
        .method("shortValue", number_get<short>)
        .method("intValue", number_get<int>)
        .method("integerValue", number_get<long>)
        .method("longValue", number_get<long>)
        .method("longLongValue", number_get<long long>)
        .method("unsignedCharValue", number_get<unsigned char>)
        .method("unsignedShortValue", number_get<unsigned short>)
        .method("unsignedIntValue", number_get<unsigned>)
        .method("unsignedIntegerValue", number_unsigned)
        .method("unsignedLongValue", number_unsigned)
        .method("unsignedLongLongValue", number_unsigned)
        .method("floatValue", number_float)
        .method("doubleValue", number_double)
        .method("boolValue", number_bool)
        .method("stringValue", number_description)
        .method("description", number_description)
        .method("compare:", number_compare)
        .method("isEqualToNumber:", number_equal_to)
        .method("isEqual:", number_equal_to)
        .method("hash", number_hash)
        .method("objCType", number_type)
        .method("copyWithZone:", number_copy)
        .method("dealloc", number_dealloc);
    g_classes.number = number.finish();
    objc::tagged_register(kNumberTag, g_classes.number);

    g_classes.null = Builder("NSNull", root)
                         .cmethod("null", null_instance)
                         .method("description", null_description)
                         .method("copyWithZone:", null_copy)
                         .finish();
    g_classes.date = Builder("NSDate", root)
                         .ivar("_impl")
                         .cmethod("date", date_now)
                         .cmethod("dateWithTimeIntervalSinceNow:", date_since_now)
                         .cmethod("dateWithTimeIntervalSince1970:", date_since_1970)
                         .cmethod("dateWithTimeIntervalSinceReferenceDate:", date_since_reference)
                         .cmethod("distantFuture", date_far_future)
                         .cmethod("distantPast", date_far_past)
                         .method("init", date_init)
                         .method("initWithTimeIntervalSinceNow:", date_init_since_now)
                         .method("timeIntervalSinceNow", date_since_now_get)
                         .method("timeIntervalSince1970", date_unix)
                         .method("timeIntervalSinceReferenceDate", date_reference)
                         .method("timeIntervalSinceDate:", date_since_date)
                         .method("dateByAddingTimeInterval:", date_adding)
                         .method("compare:", date_compare)
                         .method("isEqualToDate:", date_is_equal)
                         .method("isEqual:", date_is_equal)
                         .method("hash", date_hash)
                         .method("earlierDate:", date_earlier)
                         .method("laterDate:", date_later)
                         .method("description", date_description)
                         .method("copyWithZone:", date_copy)
                         .method("dealloc", date_dealloc)
                         .finish();
    g_classes.uuid = Builder("NSUUID", root)
                         .ivar("_impl")
                         .cmethod("UUID", uuid_make)
                         .method("init", uuid_init)
                         .method("initWithUUIDString:", uuid_init_string)
                         .method("initWithUUIDBytes:", uuid_init_bytes)
                         .method("getUUIDBytes:", uuid_get)
                         .method("UUIDString", uuid_string)
                         .method("description", uuid_string)
                         .method("isEqual:", uuid_is_equal)
                         .method("hash", uuid_hash)
                         .method("copyWithZone:", uuid_copy)
                         .method("dealloc", uuid_dealloc)
                         .finish();
    Builder("NSValue", root)
        .ivar("_impl")
        .cmethod("valueWithPoint:", value_with_point)
        .cmethod("valueWithSize:", value_with_size)
        .cmethod("valueWithRect:", value_with_rect)
        .cmethod("valueWithRange:", value_with_range)
        .cmethod("valueWithPointer:", value_with_pointer)
        .cmethod("valueWithNonretainedObject:", value_with_object)
        .cmethod("valueWithBytes:objCType:", value_with_bytes)
        .cmethod("value:withObjCType:", value_with_bytes)
        .method("initWithBytes:objCType:", value_init_bytes)
        .method("pointValue", value_point)
        .method("sizeValue", value_size)
        .method("rectValue", value_rect)
        .method("rangeValue", value_range)
        .method("pointerValue", value_pointer)
        .method("nonretainedObjectValue", value_object)
        .method("objCType", value_type)
        .method("getValue:", value_get)
        .method("getValue:size:", value_get_sized)
        .method("isEqual:", value_is_equal)
        .method("hash", value_hash)
        .method("copyWithZone:", value_copy)
        .method("dealloc", value_dealloc)
        .finish();
}

}  // namespace nightcap::darwin::fnd
