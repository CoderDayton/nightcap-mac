// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSString, NSMutableString and the constant-string class.

#include <fcntl.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <cwctype>

#include "libsystem/client_heap.h"
#include "objc/objc_runtime.h"
#include "fnd_string.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin::fnd {
namespace {

constexpr std::uint64_t kNotFound = 0x7fffffffffffffffULL;
constexpr std::uint64_t kCaseInsensitive = 1, kBackwards = 4, kAnchored = 8, kNumeric = 64;
constexpr std::uint64_t kAscii = 1, kUtf8 = 4, kLatin1 = 5, kUtf16 = 10, kUtf16Big = 0x90000100,
                        kUtf16Little = 0x94000100;

std::u16string fold(std::u16string text) {
    for (char16_t& c : text) c = static_cast<char16_t>(std::towlower(c));
    return text;
}

void check_range(const std::u16string& text, NSRange range) {
    if (range.location > text.size() || range.length > text.size() - range.location) {
        raise("NSRangeException", "range {%llu, %llu} out of bounds; string length %zu",
              static_cast<unsigned long long>(range.location), static_cast<unsigned long long>(range.length),
              text.size());
    }
}

StringState* mutable_state(Id self) {
    StringState* s = text_state(self);
    if (s == nullptr) raise("NSInvalidArgumentException", "cannot mutate an immutable string");
    s->utf8_valid = false;
    return s;
}

bool decode(const std::uint8_t* bytes, std::size_t length, std::uint64_t encoding, std::u16string& out) {
    switch (encoding) {
    case kUtf8: out = to16(std::string_view(reinterpret_cast<const char*>(bytes), length)); return true;
    case kAscii:
        for (std::size_t i = 0; i < length; ++i) {
            if (bytes[i] >= 0x80) return false;
            out.push_back(bytes[i]);
        }
        return true;
    case kLatin1:
        for (std::size_t i = 0; i < length; ++i) out.push_back(bytes[i]);
        return true;
    case kUtf16:
    case kUtf16Big:
    case kUtf16Little: {
        bool big = encoding == kUtf16Big;
        std::size_t start = 0;
        if (encoding == kUtf16 && length >= 2) {
            if (bytes[0] == 0xfe && bytes[1] == 0xff)
                big = true, start = 2;
            else if (bytes[0] == 0xff && bytes[1] == 0xfe)
                start = 2;
        }
        for (std::size_t i = start; i + 1 < length; i += 2) {
            out.push_back(static_cast<char16_t>(big ? (bytes[i] << 8 | bytes[i + 1]) : (bytes[i + 1] << 8 | bytes[i])));
        }
        return true;
    }
    default: return false;
    }
}

bool encode(const std::u16string& text, std::uint64_t encoding, std::string& out) {
    switch (encoding) {
    case kUtf8: out = to8(text); return true;
    case kAscii:
    case kLatin1:
        for (char16_t c : text) {
            if (c >= (encoding == kAscii ? 0x80 : 0x100)) return false;
            out.push_back(static_cast<char>(c));
        }
        return true;
    case kUtf16:
    case kUtf16Little:
    case kUtf16Big:
        if (encoding == kUtf16) out += "\xff\xfe";
        for (char16_t c : text) {
            const char hi = static_cast<char>(c >> 8), lo = static_cast<char>(c & 0xff);
            if (encoding == kUtf16Big)
                out += {hi, lo};
            else
                out += {lo, hi};
        }
        return true;
    default: return false;
    }
}

Id adopt(Id self, std::u16string text) {
    if (self == nullptr) return nullptr;
    if (StringState* s = text_state(self)) {
        s->text = std::move(text);
        s->utf8_valid = false;
        return self;
    }
    if (objc::class_of(self) == g_classes.heap_string) {
        if (const auto tagged = tagged_string(text)) {
            objc::release(self);
            return *tagged;
        }
    }
    state_slot(self) = new StringState{std::move(text), {}, false};
    return self;
}

// Class methods allocate through the receiver, so subclasses get their own class.
Id alloc_string(Class cls, Sel, void*) {
    if (cls == g_classes.string) cls = g_classes.heap_string;
    return objc::instance_create(cls);
}
Id alloc_string0(Class cls, Sel) { return alloc_string(cls, nullptr, nullptr); }

[[gnu::always_inline]] inline Id factory(Class cls, std::u16string text) {
    if (cls == g_classes.string || cls == g_classes.heap_string) {
        if (const auto tagged = tagged_string(text)) return *tagged;
    }
    return keep(adopt(alloc_string(cls, nullptr, nullptr), std::move(text)));
}

void string_dealloc(Id self, Sel) {
    delete text_state(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

Id init_empty(Id self, Sel) { return adopt(self, {}); }
Id init_with_string(Id self, Sel, Id other) { return adopt(self, utf16_of(other)); }
Id init_utf8(Id self, Sel, const char* text) { return adopt(self, text != nullptr ? to16(text) : std::u16string()); }
Id init_cstring(Id self, Sel, const char* text, std::uint64_t encoding) {
    std::u16string out;
    if (text == nullptr || !decode(reinterpret_cast<const std::uint8_t*>(text), std::strlen(text), encoding, out))
        return nullptr;
    return adopt(self, std::move(out));
}
Id init_characters(Id self, Sel, const char16_t* chars, std::uint64_t length) {
    return adopt(self, std::u16string(chars, length));
}
Id init_bytes(Id self, Sel, const void* bytes, std::uint64_t length, std::uint64_t encoding) {
    std::u16string out;
    if (!decode(static_cast<const std::uint8_t*>(bytes), length, encoding, out)) return nullptr;
    return adopt(self, std::move(out));
}
// The text is copied out, so a handed-over buffer is freed at once. On failure the caller keeps it, as on macOS.
Id init_bytes_no_copy(Id self, Sel, void* bytes, std::uint64_t length, std::uint64_t encoding, signed char free_it) {
    Id result = init_bytes(self, nullptr, bytes, length, encoding);
    if (result != nullptr && free_it != 0) free_client_block(bytes);
    return result;
}
Id init_data(Id self, Sel, Id data, std::uint64_t encoding) {
    const std::string_view view = data_view(data);
    return init_bytes(self, nullptr, view.data(), view.size(), encoding);
}
Id init_capacity(Id self, Sel, std::uint64_t) { return adopt(self, {}); }
Id init_format(Id self, Sel, Id format, ...) {
    std::va_list args;
    va_start(args, format);
    Id result = adopt(self, to16(format_utf8(utf8_of(format), args)));
    va_end(args);
    return result;
}
Id init_format_arguments(Id self, Sel, Id format, std::va_list args) {
    return adopt(self, to16(format_utf8(utf8_of(format), args)));
}
Id init_file(Id self, Sel, Id path, std::uint64_t encoding, Id* error) {
    if (error != nullptr) *error = nullptr;
    Id data = cmsg(g_classes.data, "dataWithContentsOfFile:", path);
    return data == nullptr ? nullptr : init_data(self, nullptr, data, encoding);
}

Id make_empty(Class cls, Sel) { return factory(cls, {}); }
Id make_string(Class cls, Sel, Id other) { return factory(cls, utf16_of(other)); }
Id make_utf8(Class cls, Sel, const char* text) { return text == nullptr ? nullptr : factory(cls, to16(text)); }
Id make_cstring(Class cls, Sel, const char* text, std::uint64_t encoding) {
    return keep(init_cstring(alloc_string(cls, nullptr, nullptr), nullptr, text, encoding));
}
Id make_characters(Class cls, Sel, const char16_t* chars, std::uint64_t length) {
    return factory(cls, std::u16string(chars, length));
}
Id make_format(Class cls, Sel, Id format, ...) {
    std::va_list args;
    va_start(args, format);
    Id result = factory(cls, to16(format_utf8(utf8_of(format), args)));
    va_end(args);
    return result;
}
// File URLs only: a string is never fetched from the network here.
Id init_url(Id self, Sel, Id url, std::uint64_t encoding, Id* error) {
    if (error != nullptr) *error = nullptr;
    if (url == nullptr || msg<signed char>(url, "isFileURL") == 0) return nullptr;
    return init_file(self, nullptr, msg(url, "path"), encoding, error);
}

Id make_file(Class cls, Sel, Id path, std::uint64_t encoding, Id* error) {
    return keep(init_file(alloc_string(cls, nullptr, nullptr), nullptr, path, encoding, error));
}
Id make_url(Class cls, Sel, Id url, std::uint64_t encoding, Id* error) {
    return keep(init_url(alloc_string(cls, nullptr, nullptr), nullptr, url, encoding, error));
}
Id make_capacity(Class cls, Sel, std::uint64_t) { return factory(cls, {}); }

std::uint64_t string_length(Id self, Sel) { return utf16_of(self).size(); }
std::uint16_t string_char_at(Id self, Sel, std::uint64_t index) {
    const std::u16string text = utf16_of(self);
    if (index >= text.size())
        raise("NSRangeException", "index %llu beyond bounds", static_cast<unsigned long long>(index));
    return text[index];
}
const char* string_utf8_string(Id self, Sel) { return utf8_pointer(self); }
std::uint64_t string_byte_length(Id self, Sel, std::uint64_t encoding) {
    std::string bytes;
    return encode(utf16_of(self), encoding, bytes) ? bytes.size() : 0;
}
bool string_get_cstring(Id self, Sel, char* buffer, std::uint64_t max, std::uint64_t encoding) {
    std::string bytes;
    if (!encode(utf16_of(self), encoding, bytes) || bytes.size() + 1 > max) return false;
    std::memcpy(buffer, bytes.c_str(), bytes.size() + 1);
    return true;
}
const char* string_cstring(Id self, Sel, std::uint64_t encoding) {
    return encoding == kUtf8 || encoding == kAscii ? utf8_pointer(self) : nullptr;
}
void string_get_characters(Id self, Sel, char16_t* buffer, NSRange range) {
    const std::u16string text = utf16_of(self);
    check_range(text, range);
    std::memcpy(buffer, text.data() + range.location, range.length * sizeof(char16_t));
}
Id string_data(Id self, Sel, std::uint64_t encoding, bool) {
    std::string bytes;
    if (!encode(utf16_of(self), encoding, bytes)) return nullptr;
    return data_from(bytes.data(), bytes.size());
}
Id string_data_strict(Id self, Sel sel, std::uint64_t encoding) { return string_data(self, sel, encoding, false); }
// NSCocoaErrorDomain write failure codes.
constexpr std::int64_t kNoSuchFile = 4, kWriteUnknown = 512, kWriteNoPermission = 513, kWriteInvalidName = 514,
                       kWriteBadEncoding = 517, kWriteUnsupportedScheme = 518, kWriteOutOfSpace = 640,
                       kWriteReadOnlyVolume = 642;

Id write_error(std::int64_t code, const std::string& path, int posix) {
    Class error_class = objc::class_named("NSError");
    std::vector<std::pair<Id, Id>> info{{constant_string("NSFilePath"), string_utf8(path)}};
    std::string text = "The file couldn’t be saved.";
    if (code == kWriteBadEncoding)
        text = "The file couldn’t be saved because the specified text encoding isn’t applicable.";
    if (posix != 0) {
        Id underlying =
            msg(as_id(error_class), "errorWithDomain:code:userInfo:", constant_string("NSPOSIXErrorDomain"),
                std::int64_t{posix},
                dictionary_from({{constant_string("NSLocalizedDescription"), string_utf8(std::strerror(posix))}}));
        info.emplace_back(constant_string("NSUnderlyingError"), underlying);
    }
    info.emplace_back(constant_string("NSLocalizedDescription"), string_utf8(text));
    return msg(as_id(error_class), "errorWithDomain:code:userInfo:", constant_string("NSCocoaErrorDomain"), code,
               dictionary_from(info));
}
std::int64_t write_code(int posix) {
    switch (posix) {
    case ENOENT:
    case ENOTDIR: return kNoSuchFile;
    case EACCES:
    case EPERM: return kWriteNoPermission;
    case ENOSPC:
    case EDQUOT: return kWriteOutOfSpace;
    case EROFS: return kWriteReadOnlyVolume;
    case ENAMETOOLONG: return kWriteInvalidName;
    default: return kWriteUnknown;
    }
}

bool write_all(int fd, const std::string& bytes) {
    for (std::size_t done = 0; done < bytes.size();) {
        const ssize_t n = ::write(fd, bytes.data() + done, bytes.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        done += static_cast<std::size_t>(n);
    }
    return true;
}

// Atomically: into a new file beside the target, then renamed over it, so a reader sees the old or the new text.
bool write_text(Id self, const std::string& path, bool atomically, std::uint64_t encoding, Id* error) {
    if (error != nullptr) *error = nullptr;
    std::string bytes;
    if (!encode(utf16_of(self), encoding, bytes)) {
        if (error != nullptr) *error = write_error(kWriteBadEncoding, path, 0);
        return false;
    }
    static std::atomic<unsigned> counter{0};
    const std::string target =
        atomically ? path + ".nightcap-" + std::to_string(::getpid()) + "-" + std::to_string(counter++) : path;
    const int fd = ::open(target.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC | (atomically ? O_EXCL : O_TRUNC), 0666);
    int failure = fd < 0 ? errno : 0;
    if (fd >= 0) {
        if (!write_all(fd, bytes)) failure = errno != 0 ? errno : EIO;
        if (::close(fd) != 0 && failure == 0) failure = errno;
        if (atomically && failure == 0 && ::rename(target.c_str(), path.c_str()) != 0) failure = errno;
        if (atomically && failure != 0) ::unlink(target.c_str());
    }
    if (failure != 0 && error != nullptr) *error = write_error(write_code(failure), path, failure);
    return failure == 0;
}
bool string_write_file(Id self, Sel, Id path, bool atomically, std::uint64_t encoding, Id* error) {
    if (path == nullptr) {
        if (error != nullptr) *error = write_error(kNoSuchFile, "", ENOENT);
        return false;
    }
    return write_text(self, utf8_of(path), atomically, encoding, error);
}
bool string_write_url(Id self, Sel, Id url, bool atomically, std::uint64_t encoding, Id* error) {
    Id path = url != nullptr && msg<bool>(url, "isFileURL") ? msg(url, "path") : nullptr;
    if (path == nullptr) {
        if (error != nullptr)
            *error = write_error(kWriteUnsupportedScheme, url != nullptr ? utf8_of(msg(url, "absoluteString")) : "", 0);
        return false;
    }
    return write_text(self, utf8_of(path), atomically, encoding, error);
}

Id string_substring_from(Id self, Sel, std::uint64_t index) {
    const std::u16string text = utf16_of(self);
    check_range(text, {index, 0});
    return string_from(text.substr(index));
}
Id string_substring_to(Id self, Sel, std::uint64_t index) {
    const std::u16string text = utf16_of(self);
    check_range(text, {0, index});
    return string_from(text.substr(0, index));
}
Id string_substring_range(Id self, Sel, NSRange range) {
    const std::u16string text = utf16_of(self);
    check_range(text, range);
    return string_from(text.substr(range.location, range.length));
}

std::int64_t compare_text(std::u16string a, std::u16string b, std::uint64_t options) {
    if ((options & kCaseInsensitive) != 0) a = fold(std::move(a)), b = fold(std::move(b));
    if ((options & kNumeric) != 0) {
        std::size_t i = 0, j = 0;
        while (i < a.size() && j < b.size()) {
            if (std::iswdigit(a[i]) != 0 && std::iswdigit(b[j]) != 0) {
                std::size_t ei = i, ej = j;
                while (ei < a.size() && std::iswdigit(a[ei]) != 0) ++ei;
                while (ej < b.size() && std::iswdigit(b[ej]) != 0) ++ej;
                const unsigned long long x = std::stoull(to8(a.substr(i, ei - i))),
                                         y = std::stoull(to8(b.substr(j, ej - j)));
                if (x != y) return x < y ? -1 : 1;
                i = ei, j = ej;
            } else {
                if (a[i] != b[j]) return a[i] < b[j] ? -1 : 1;
                ++i, ++j;
            }
        }
        return i < a.size() ? 1 : j < b.size() ? -1 : 0;
    }
    const int r = a.compare(b);
    return r < 0 ? -1 : r > 0 ? 1 : 0;
}
std::int64_t string_compare(Id self, Sel, Id other) { return compare_text(utf16_of(self), utf16_of(other), 0); }
std::int64_t string_compare_options(Id self, Sel, Id other, std::uint64_t options) {
    return compare_text(utf16_of(self), utf16_of(other), options);
}
std::int64_t string_compare_insensitive(Id self, Sel, Id other) {
    return compare_text(utf16_of(self), utf16_of(other), kCaseInsensitive);
}
bool string_equal_to(Id self, Sel, Id other) { return is_string(other) && utf16_of(self) == utf16_of(other); }
bool string_is_equal(Id self, Sel, Id other) { return self == other || string_equal_to(self, nullptr, other); }
std::uint64_t string_hash(Id self, Sel) {
    std::uint64_t h = 1469598103934665603ULL;
    for (char16_t c : utf16_of(self)) h = (h ^ c) * 1099511628211ULL;
    return h;
}

NSRange find(const std::u16string& hay, std::u16string needle, std::uint64_t options, NSRange within) {
    std::u16string text = hay.substr(within.location, within.length);
    if ((options & kCaseInsensitive) != 0) text = fold(std::move(text)), needle = fold(std::move(needle));
    std::size_t at = std::u16string::npos;
    if ((options & kAnchored) != 0) {
        if (needle.size() <= text.size()) {
            const std::size_t start = (options & kBackwards) != 0 ? text.size() - needle.size() : 0;
            if (text.compare(start, needle.size(), needle) == 0) at = start;
        }
    } else {
        at = (options & kBackwards) != 0 ? text.rfind(needle) : text.find(needle);
    }
    if (at == std::u16string::npos || needle.empty()) return {kNotFound, 0};
    return {within.location + at, needle.size()};
}
bool is_combining(char16_t c) {
    return (c >= 0x0300 && c <= 0x036F) || (c >= 0x1AB0 && c <= 0x1AFF) || (c >= 0x20D0 && c <= 0x20FF) ||
           (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xFE20 && c <= 0xFE2F);
}
// A surrogate pair plus any combining marks that follow it.
NSRange string_composed_at(Id self, Sel, std::uint64_t index) {
    const std::u16string text = utf16_of(self);
    check_range(text, {index, 1});
    std::uint64_t start = index;
    while (start > 0) {
        if (is_combining(text[start])) {
            --start;
        } else if (text[start] >= 0xDC00 && text[start] <= 0xDFFF && text[start - 1] >= 0xD800 &&
                   text[start - 1] <= 0xDBFF) {
            --start;
            break;
        } else {
            break;
        }
    }
    std::uint64_t end = start + 1;
    if (text[start] >= 0xD800 && text[start] <= 0xDBFF && end < text.size() && text[end] >= 0xDC00 &&
        text[end] <= 0xDFFF)
        ++end;
    while (end < text.size() && is_combining(text[end])) ++end;
    return {start, end - start};
}
NSRange string_range_of(Id self, Sel, Id other) {
    const std::u16string text = utf16_of(self);
    return find(text, utf16_of(other), 0, {0, text.size()});
}
NSRange string_range_of_options(Id self, Sel, Id other, std::uint64_t options) {
    const std::u16string text = utf16_of(self);
    return find(text, utf16_of(other), options, {0, text.size()});
}
NSRange string_range_of_range(Id self, Sel, Id other, std::uint64_t options, NSRange range) {
    const std::u16string text = utf16_of(self);
    check_range(text, range);
    return find(text, utf16_of(other), options, range);
}
bool string_contains(Id self, Sel, Id other) { return string_range_of(self, nullptr, other).location != kNotFound; }
bool string_has_prefix(Id self, Sel, Id prefix) { return utf16_of(self).starts_with(utf16_of(prefix)); }
bool string_has_suffix(Id self, Sel, Id suffix) { return utf16_of(self).ends_with(utf16_of(suffix)); }

Id string_appending(Id self, Sel, Id other) { return string_from(utf16_of(self) + utf16_of(other)); }
Id string_appending_format(Id self, Sel, Id format, ...) {
    std::va_list args;
    va_start(args, format);
    Id result = string_from(utf16_of(self) + to16(format_utf8(utf8_of(format), args)));
    va_end(args);
    return result;
}
Id string_components(Id self, Sel, Id separator) {
    const std::u16string text = utf16_of(self), sep = utf16_of(separator);
    std::vector<Id> parts;
    std::size_t start = 0;
    while (!sep.empty()) {
        const std::size_t at = text.find(sep, start);
        if (at == std::u16string::npos) break;
        parts.push_back(string_from(text.substr(start, at - start)));
        start = at + sep.size();
    }
    parts.push_back(string_from(text.substr(start)));
    return array_from(parts);
}
std::u16string replace_all(std::u16string text, const std::u16string& from, const std::u16string& to,
                           std::uint64_t options) {
    if (from.empty()) return text;
    std::size_t at = 0;
    while ((at = text.find(from, at)) != std::u16string::npos) {
        text.replace(at, from.size(), to);
        at += to.size();
    }
    (void)options;
    return text;
}
Id string_replacing(Id self, Sel, Id from, Id to) {
    return string_from(replace_all(utf16_of(self), utf16_of(from), utf16_of(to), 0));
}
Id string_lower(Id self, Sel) {
    std::u16string text = utf16_of(self);
    for (char16_t& c : text) c = static_cast<char16_t>(std::towlower(c));
    return string_from(std::move(text));
}
Id string_upper(Id self, Sel) {
    std::u16string text = utf16_of(self);
    for (char16_t& c : text) c = static_cast<char16_t>(std::towupper(c));
    return string_from(std::move(text));
}
Id string_capitalized(Id self, Sel) {
    std::u16string text = utf16_of(self);
    bool start = true;
    for (char16_t& c : text) {
        c = static_cast<char16_t>(start ? std::towupper(c) : std::towlower(c));
        start = std::iswalnum(c) == 0;
    }
    return string_from(std::move(text));
}
std::int64_t string_int(Id self, Sel) { return std::strtoll(utf8_pointer(self), nullptr, 10); }
std::int32_t string_int32(Id self, Sel) {
    return static_cast<std::int32_t>(std::strtol(utf8_pointer(self), nullptr, 10));
}
double string_double(Id self, Sel) { return std::strtod(utf8_pointer(self), nullptr); }
float string_float(Id self, Sel) { return std::strtof(utf8_pointer(self), nullptr); }
bool string_bool(Id self, Sel) {
    const char* p = utf8_pointer(self);
    while (*p == ' ' || *p == '\t' || *p == '\n') ++p;
    if (*p == '-' || *p == '+') ++p;
    while (*p == '0') ++p;
    return std::strchr("123456789yYtT", *p) != nullptr && *p != '\0';
}
Id string_self(Id self, Sel) { return self; }
Id string_copy(Id self, Sel, void*) {
    return text_state(self) != nullptr && objc::class_of(self) == g_classes.mutable_string ? new_string(utf16_of(self))
                                                                                           : objc::retain(self);
}
Id string_mutable_copy(Id self, Sel, void*) {
    Id copy = objc::instance_create(g_classes.mutable_string);
    return adopt(copy, utf16_of(self));
}

std::vector<std::u16string> path_parts(const std::u16string& path) {
    std::vector<std::u16string> parts;
    std::size_t start = 0;
    if (path.starts_with(u"/")) parts.push_back(u"/"), start = 1;
    while (start < path.size()) {
        std::size_t end = path.find(u'/', start);
        if (end == std::u16string::npos) end = path.size();
        if (end > start) parts.push_back(path.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}
Id string_last_component(Id self, Sel) {
    const auto parts = path_parts(utf16_of(self));
    return string_from(parts.empty() ? u"" : parts.back());
}
Id string_deleting_last(Id self, Sel) {
    auto parts = path_parts(utf16_of(self));
    if (parts.size() <= 1) return string_from(parts.empty() ? u"" : parts[0] == u"/" ? u"/" : u"");
    parts.pop_back();
    std::u16string out;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 1 || (i == 1 && parts[0] != u"/")) out += u'/';
        out += parts[i];
    }
    return string_from(out);
}
Id string_appending_component(Id self, Sel, Id component) {
    std::u16string out = utf16_of(self);
    const std::u16string tail = utf16_of(component);
    if (!out.empty() && !out.ends_with(u"/") && !tail.empty()) out += u'/';
    return string_from(out + tail);
}
Id string_extension(Id self, Sel) {
    const auto parts = path_parts(utf16_of(self));
    if (parts.empty()) return string_from(u"");
    const std::size_t dot = parts.back().rfind(u'.');
    return string_from(dot == std::u16string::npos || dot == 0 ? u"" : parts.back().substr(dot + 1));
}
Id string_appending_extension(Id self, Sel, Id extension) {
    return string_from(utf16_of(self) + u"." + utf16_of(extension));
}
Id string_deleting_extension(Id self, Sel) {
    std::u16string text = utf16_of(self);
    const std::size_t slash = text.rfind(u'/');
    const std::size_t dot = text.rfind(u'.');
    if (dot != std::u16string::npos && dot > 0 && (slash == std::u16string::npos || dot > slash + 1)) text.erase(dot);
    return string_from(text);
}
bool string_is_absolute(Id self, Sel) { return utf16_of(self).starts_with(u"/"); }
Id string_path_components(Id self, Sel) {
    std::vector<Id> out;
    for (const auto& part : path_parts(utf16_of(self))) out.push_back(string_from(part));
    return array_from(out);
}
Id string_expand_tilde(Id self, Sel) {
    std::string path = utf8_of(self);
    if (path == "~" || path.starts_with("~/")) {
        const char* home = home_directory();
        path = std::string(home != nullptr ? home : "") + path.substr(1);
    }
    return string_utf8(path);
}
Id make_path(Class, Sel, Id components) {
    std::u16string out;
    const auto* items = array_items(components);
    for (std::size_t i = 0; items != nullptr && i < items->size(); ++i) {
        const std::u16string part = utf16_of((*items)[i]);
        if (!out.empty() && !out.ends_with(u"/")) out += u'/';
        out += part;
    }
    return string_from(out);
}

// Percent encoding for URLs.
Id string_percent_decode(Id self, Sel) {
    const std::string in = utf8_of(self);
    std::string out;
    for (std::size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size() + 0 && std::isxdigit(static_cast<unsigned char>(in[i + 1])) != 0 &&
            std::isxdigit(static_cast<unsigned char>(in[i + 2])) != 0) {
            out.push_back(static_cast<char>(std::stoi(in.substr(i + 1, 2), nullptr, 16)));
            i += 2;
        } else {
            out.push_back(in[i]);
        }
    }
    return string_utf8(out);
}

// Mutable strings.
void mutable_append(Id self, Sel, Id other) { mutable_state(self)->text += utf16_of(other); }
void mutable_append_format(Id self, Sel, Id format, ...) {
    std::va_list args;
    va_start(args, format);
    mutable_state(self)->text += to16(format_utf8(utf8_of(format), args));
    va_end(args);
}
void mutable_set(Id self, Sel, Id other) { mutable_state(self)->text = utf16_of(other); }
void mutable_insert(Id self, Sel, Id other, std::uint64_t index) {
    StringState* s = mutable_state(self);
    check_range(s->text, {index, 0});
    s->text.insert(index, utf16_of(other));
}
void mutable_delete(Id self, Sel, NSRange range) {
    StringState* s = mutable_state(self);
    check_range(s->text, range);
    s->text.erase(range.location, range.length);
}
void mutable_replace_range(Id self, Sel, NSRange range, Id other) {
    StringState* s = mutable_state(self);
    check_range(s->text, range);
    s->text.replace(range.location, range.length, utf16_of(other));
}
std::uint64_t mutable_replace_all(Id self, Sel, Id from, Id to, std::uint64_t options, NSRange) {
    StringState* s = mutable_state(self);
    const std::u16string before = s->text;
    s->text = replace_all(before, utf16_of(from), utf16_of(to), options);
    return before == s->text ? 0 : 1;
}

std::uint64_t constant_length(Id self, Sel) {
    const auto* literal = reinterpret_cast<const ConstantLayout*>(self);
    return (literal->flags & 0x10) != 0 ? static_cast<std::uint64_t>(literal->length) : utf16_of(self).size();
}
Id constant_copy(Id self, Sel, void*) { return self; }

}  // namespace

void define_strings() {
    Class root = &objc::g_nsobject_class;
    Builder base("NSString", root);
    base.cmethod("alloc", alloc_string0)
        .cmethod("allocWithZone:", alloc_string)
        .cmethod("string", make_empty)
        .cmethod("stringWithString:", make_string)
        .cmethod("stringWithUTF8String:", make_utf8)
        .cmethod("stringWithCString:encoding:", make_cstring)
        .cmethod("stringWithCharacters:length:", make_characters)
        .cmethod("stringWithContentsOfFile:encoding:error:", make_file, "@40@0:8@16Q24^@32")
        .cmethod("stringWithContentsOfURL:encoding:error:", make_url, "@40@0:8@16Q24^@32")
        .cmethod("pathWithComponents:", make_path)
        .craw("stringWithFormat:", make_format, "@24@0:8@16")
        .craw("localizedStringWithFormat:", make_format, "@24@0:8@16")
        .method("init", init_empty)
        .method("initWithString:", init_with_string)
        .method("initWithUTF8String:", init_utf8)
        .method("initWithCString:encoding:", init_cstring)
        .method("initWithCharacters:length:", init_characters)
        .method("initWithBytes:length:encoding:", init_bytes)
        .method("initWithBytesNoCopy:length:encoding:freeWhenDone:", init_bytes_no_copy)
        .method("rangeOfComposedCharacterSequenceAtIndex:", string_composed_at)
        .method("initWithData:encoding:", init_data)
        .method("initWithContentsOfFile:encoding:error:", init_file, "@40@0:8@16Q24^@32")
        .method("initWithContentsOfURL:encoding:error:", init_url, "@40@0:8@16Q24^@32")
        .method("initWithFormat:arguments:", init_format_arguments)
        .raw("initWithFormat:", init_format, "@24@0:8@16")
        .method("length", string_length)
        .method("characterAtIndex:", string_char_at)
        .method("UTF8String", string_utf8_string)
        .method("lengthOfBytesUsingEncoding:", string_byte_length)
        .method("getCString:maxLength:encoding:", string_get_cstring)
        .method("cStringUsingEncoding:", string_cstring)
        .method("getCharacters:range:", string_get_characters)
        .method("dataUsingEncoding:allowLossyConversion:", string_data)
        .method("dataUsingEncoding:", string_data_strict)
        .method("writeToFile:atomically:encoding:error:", string_write_file, "c44@0:8@16c24Q28^@36")
        .method("writeToURL:atomically:encoding:error:", string_write_url, "c44@0:8@16c24Q28^@36")
        .method("substringFromIndex:", string_substring_from)
        .method("substringToIndex:", string_substring_to)
        .method("substringWithRange:", string_substring_range)
        .method("compare:", string_compare)
        .method("compare:options:", string_compare_options)
        .method("caseInsensitiveCompare:", string_compare_insensitive)
        .method("isEqualToString:", string_equal_to)
        .method("isEqual:", string_is_equal)
        .method("hash", string_hash)
        .method("rangeOfString:", string_range_of)
        .method("rangeOfString:options:", string_range_of_options)
        .method("rangeOfString:options:range:", string_range_of_range)
        .method("containsString:", string_contains)
        .method("hasPrefix:", string_has_prefix)
        .method("hasSuffix:", string_has_suffix)
        .method("stringByAppendingString:", string_appending)
        .raw("stringByAppendingFormat:", string_appending_format, "@24@0:8@16")
        .method("componentsSeparatedByString:", string_components)
        .method("stringByReplacingOccurrencesOfString:withString:", string_replacing)
        .method("lowercaseString", string_lower)
        .method("uppercaseString", string_upper)
        .method("capitalizedString", string_capitalized)
        .method("intValue", string_int32)
        .method("integerValue", string_int)
        .method("longLongValue", string_int)
        .method("doubleValue", string_double)
        .method("floatValue", string_float)
        .method("boolValue", string_bool)
        .method("description", string_self)
        .method("copyWithZone:", string_copy)
        .method("mutableCopyWithZone:", string_mutable_copy)
        .method("lastPathComponent", string_last_component)
        .method("stringByDeletingLastPathComponent", string_deleting_last)
        .method("stringByAppendingPathComponent:", string_appending_component)
        .method("pathExtension", string_extension)
        .method("stringByAppendingPathExtension:", string_appending_extension)
        .method("stringByDeletingPathExtension", string_deleting_extension)
        .method("isAbsolutePath", string_is_absolute)
        .method("pathComponents", string_path_components)
        .method("stringByExpandingTildeInPath", string_expand_tilde)
        .method("stringByStandardizingPath", string_self)
        .method("stringByRemovingPercentEncoding", string_percent_decode)
        .method("fileSystemRepresentation", string_utf8_string);
    g_classes.string = base.finish();

    g_classes.heap_string =
        Builder("NSHeapString", g_classes.string).ivar("_impl").method("dealloc", string_dealloc).finish();
    g_classes.mutable_string = Builder("NSMutableString", g_classes.string)
                                   .ivar("_impl")
                                   .cmethod("stringWithCapacity:", make_capacity)
                                   .method("initWithCapacity:", init_capacity)
                                   .method("appendString:", mutable_append)
                                   .raw("appendFormat:", mutable_append_format, "v24@0:8@16")
                                   .method("setString:", mutable_set)
                                   .method("insertString:atIndex:", mutable_insert)
                                   .method("deleteCharactersInRange:", mutable_delete)
                                   .method("replaceCharactersInRange:withString:", mutable_replace_range)
                                   .method("replaceOccurrencesOfString:withString:options:range:", mutable_replace_all)
                                   .method("dealloc", string_dealloc)
                                   .finish();
    g_classes.constant_string = Builder("NSConstantString", g_classes.string)
                                    .ivar("_flags")
                                    .ivar("_data")
                                    .ivar("_length")
                                    .method("length", constant_length)
                                    .method("copyWithZone:", constant_copy)
                                    .method("dealloc", constant_copy)
                                    .finish();
    objc::info_of(g_classes.constant_string)->constants = true;
    objc::tagged_register(kTaggedStringTag, Builder("NSTaggedPointerString", g_classes.string).finish());
}

}  // namespace nightcap::darwin::fnd
