// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSData and NSMutableData.

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "libsystem/client_heap.h"
#include "libsystem/file_overlay.h"
#include "fnd_string.h"

namespace nightcap::darwin::fnd {
namespace {

using Bytes = std::vector<std::uint8_t>;
Bytes& bytes_of(Id self) { return *state<Bytes>(self); }

Id adopt(Id self, Bytes bytes) {
    state_slot(self) = new Bytes(std::move(bytes));
    return self;
}
Bytes copy_of(const void* p, std::uint64_t n) {
    const auto* b = static_cast<const std::uint8_t*>(p);
    return p == nullptr ? Bytes(n) : Bytes(b, b + n);
}
void data_dealloc(Id self, Sel) {
    delete state<Bytes>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

bool read_file(Id path, Bytes& out) {
    std::string overlay;
    std::FILE* file = std::fopen(overlay_read_path(utf8_pointer(path), overlay), "rb");
    if (file == nullptr) return false;
    std::uint8_t chunk[65536];
    std::size_t n;
    while ((n = std::fread(chunk, 1, sizeof chunk, file)) > 0) out.insert(out.end(), chunk, chunk + n);
    std::fclose(file);
    return true;
}

Id data_init(Id self, Sel) { return adopt(self, {}); }
Id data_init_bytes(Id self, Sel, const void* p, std::uint64_t n) { return adopt(self, copy_of(p, n)); }
Id data_init_nocopy(Id self, Sel, void* p, std::uint64_t n, bool free_when_done) {
    adopt(self, copy_of(p, n));
    // The client's malloc may be its own mimalloc, so the block goes back through the client's free.
    if (free_when_done) free_client_block(p);
    return self;
}
Id data_init_data(Id self, Sel, Id other) { return adopt(self, other != nullptr ? bytes_of(other) : Bytes{}); }
Id data_init_file(Id self, Sel, Id path) {
    Bytes bytes;
    if (!read_file(path, bytes)) {
        objc::release(self);
        return nullptr;
    }
    return adopt(self, std::move(bytes));
}
Id data_init_length(Id self, Sel, std::uint64_t n) { return adopt(self, Bytes(n)); }
Id data_init_base64(Id self, Sel, Id text, std::uint64_t) {
    static const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    Bytes out;
    std::uint32_t acc = 0;
    int bits = 0;
    for (char c : utf8_of(text)) {
        if (c == '=' || c == '\n' || c == '\r') continue;
        const std::size_t at = alphabet.find(c);
        if (at == std::string::npos) {
            objc::release(self);
            return nullptr;
        }
        acc = (acc << 6) | static_cast<std::uint32_t>(at);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>(acc >> bits));
        }
    }
    return adopt(self, std::move(out));
}

Id data_make(Class cls, Sel) { return keep(data_init(objc::instance_create(cls), nullptr)); }
Id data_make_bytes(Class cls, Sel, const void* p, std::uint64_t n) {
    return keep(data_init_bytes(objc::instance_create(cls), nullptr, p, n));
}
Id data_make_data(Class cls, Sel, Id other) { return keep(data_init_data(objc::instance_create(cls), nullptr, other)); }
Id data_make_file(Class cls, Sel, Id path) {
    Id self = data_init_file(objc::instance_create(cls), nullptr, path);
    return self != nullptr ? keep(self) : nullptr;
}
Id data_make_capacity(Class cls, Sel, std::uint64_t) { return data_make(cls, nullptr); }
Id data_make_length(Class cls, Sel, std::uint64_t n) {
    return keep(data_init_length(objc::instance_create(cls), nullptr, n));
}

std::uint64_t data_length(Id self, Sel) { return bytes_of(self).size(); }
const void* data_bytes(Id self, Sel) { return bytes_of(self).data(); }
void* data_mutable_bytes(Id self, Sel) { return bytes_of(self).data(); }
Id data_subdata(Id self, Sel, NSRange range) {
    const Bytes& b = bytes_of(self);
    if (range.location > b.size() || range.length > b.size() - range.location) {
        raise("NSRangeException", "range {%llu, %llu} out of bounds", static_cast<unsigned long long>(range.location),
              static_cast<unsigned long long>(range.length));
    }
    return data_from(b.data() + range.location, range.length);
}
void data_get_bytes(Id self, Sel, void* out, std::uint64_t n) {
    std::memcpy(out, bytes_of(self).data(), std::min<std::uint64_t>(n, bytes_of(self).size()));
}
void data_get_bytes_range(Id self, Sel, void* out, NSRange range) {
    const Bytes& b = bytes_of(self);
    if (range.location <= b.size())
        std::memcpy(out, b.data() + range.location, std::min<std::uint64_t>(range.length, b.size() - range.location));
}
bool data_is_equal(Id self, Sel, Id other) {
    return other != nullptr && is_kind(other, g_classes.data) && bytes_of(self) == bytes_of(other);
}
std::uint64_t data_hash(Id self, Sel) {
    std::uint64_t h = 1469598103934665603ULL;
    for (std::uint8_t b : bytes_of(self)) h = (h ^ b) * 1099511628211ULL;
    return h;
}
bool data_write(Id self, Sel, Id path, bool) {
    std::FILE* file = std::fopen(utf8_pointer(path), "wb");
    if (file == nullptr) return false;
    const bool ok = std::fwrite(bytes_of(self).data(), 1, bytes_of(self).size(), file) == bytes_of(self).size();
    return std::fclose(file) == 0 && ok;
}
Id data_base64(Id self, Sel, std::uint64_t) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const Bytes& b = bytes_of(self);
    std::string out;
    for (std::size_t i = 0; i < b.size(); i += 3) {
        const std::uint32_t v = static_cast<std::uint32_t>(b[i] << 16) |
                                (i + 1 < b.size() ? static_cast<std::uint32_t>(b[i + 1] << 8) : 0) |
                                (i + 2 < b.size() ? b[i + 2] : 0u);
        out += alphabet[(v >> 18) & 63];
        out += alphabet[(v >> 12) & 63];
        out += i + 1 < b.size() ? alphabet[(v >> 6) & 63] : '=';
        out += i + 2 < b.size() ? alphabet[v & 63] : '=';
    }
    return string_utf8(out);
}
Id data_copy(Id self, Sel, void*) {
    if (objc::class_of(self) == g_classes.data) return objc::retain(self);
    return adopt(objc::instance_create(g_classes.data), bytes_of(self));
}
Id data_mutable_copy(Id self, Sel, void*) {
    return adopt(objc::instance_create(g_classes.mutable_data), bytes_of(self));
}
Id data_description(Id self, Sel) {
    std::string out = "<";
    char hex[4];
    for (std::size_t i = 0; i < bytes_of(self).size(); ++i) {
        if (i != 0 && i % 4 == 0) out += ' ';
        std::snprintf(hex, sizeof hex, "%02x", bytes_of(self)[i]);
        out += hex;
    }
    return string_utf8(out + ">");
}

void mutable_append_bytes(Id self, Sel, const void* p, std::uint64_t n) {
    const auto* b = static_cast<const std::uint8_t*>(p);
    bytes_of(self).insert(bytes_of(self).end(), b, b + n);
}
void mutable_append_data(Id self, Sel, Id other) {
    const Bytes copy = bytes_of(other);
    bytes_of(self).insert(bytes_of(self).end(), copy.begin(), copy.end());
}
void mutable_set_length(Id self, Sel, std::uint64_t n) { bytes_of(self).resize(n); }
void mutable_increase(Id self, Sel, std::uint64_t n) { bytes_of(self).resize(bytes_of(self).size() + n); }
void mutable_replace(Id self, Sel, NSRange range, const void* p) {
    Bytes& b = bytes_of(self);
    if (range.location > b.size() || range.length > b.size() - range.location)
        raise("NSRangeException", "range out of bounds");
    std::memcpy(b.data() + range.location, p, range.length);
}
Id mutable_init_capacity(Id self, Sel, std::uint64_t) { return adopt(self, {}); }

}  // namespace

Id new_data_from(const void* bytes, std::size_t length) {
    return adopt(objc::instance_create(g_classes.data), copy_of(bytes, length));
}
std::string_view data_view(Id data) {
    if (data == nullptr || !is_kind(data, g_classes.data)) return {};
    const Bytes& b = bytes_of(data);
    return {reinterpret_cast<const char*>(b.data()), b.size()};
}

void define_data() {
    g_classes.data = Builder("NSData", &objc::g_nsobject_class)
                         .ivar("_impl")
                         .cmethod("data", data_make)
                         .cmethod("dataWithBytes:length:", data_make_bytes)
                         .cmethod("dataWithData:", data_make_data)
                         .cmethod("dataWithContentsOfFile:", data_make_file)
                         .cmethod("dataWithLength:", data_make_length)
                         .method("init", data_init)
                         .method("initWithBytes:length:", data_init_bytes)
                         .method("initWithBytesNoCopy:length:freeWhenDone:", data_init_nocopy)
                         .method("initWithData:", data_init_data)
                         .method("initWithContentsOfFile:", data_init_file)
                         .method("initWithLength:", data_init_length)
                         .method("initWithBase64EncodedString:options:", data_init_base64)
                         .method("length", data_length)
                         .method("bytes", data_bytes)
                         .method("mutableBytes", data_mutable_bytes)
                         .method("subdataWithRange:", data_subdata)
                         .method("getBytes:length:", data_get_bytes)
                         .method("getBytes:range:", data_get_bytes_range)
                         .method("isEqualToData:", data_is_equal)
                         .method("isEqual:", data_is_equal)
                         .method("hash", data_hash)
                         .method("writeToFile:atomically:", data_write)
                         .method("base64EncodedStringWithOptions:", data_base64)
                         .method("copyWithZone:", data_copy)
                         .method("mutableCopyWithZone:", data_mutable_copy)
                         .method("description", data_description)
                         .method("dealloc", data_dealloc)
                         .finish();
    g_classes.mutable_data = Builder("NSMutableData", g_classes.data)
                                 .cmethod("dataWithCapacity:", data_make_capacity)
                                 .method("initWithCapacity:", mutable_init_capacity)
                                 .method("appendBytes:length:", mutable_append_bytes)
                                 .method("appendData:", mutable_append_data)
                                 .method("setLength:", mutable_set_length)
                                 .method("increaseLengthBy:", mutable_increase)
                                 .method("replaceBytesInRange:withBytes:", mutable_replace)
                                 .finish();
}

}  // namespace nightcap::darwin::fnd
