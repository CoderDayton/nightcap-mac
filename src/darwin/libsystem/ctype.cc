// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Darwin's ctype. Its <ctype.h> macros compile to inline reads of
// _DefaultRuneLocale.__runetype[c] for ASCII, and call __maskrune,
// __tolower and __toupper otherwise, so the table layout is ABI.

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "registry.h"

namespace nightcap::darwin {
namespace {

// Class bits as in macOS <runetype.h>; the low byte holds a digit's value.
constexpr std::uint32_t kAlpha = 0x100;
constexpr std::uint32_t kControl = 0x200;
constexpr std::uint32_t kDigit = 0x400;
constexpr std::uint32_t kGraph = 0x800;
constexpr std::uint32_t kLower = 0x1000;
constexpr std::uint32_t kPunct = 0x2000;
constexpr std::uint32_t kSpace = 0x4000;
constexpr std::uint32_t kUpper = 0x8000;
constexpr std::uint32_t kHex = 0x10000;
constexpr std::uint32_t kBlank = 0x20000;
constexpr std::uint32_t kPrint = 0x40000;
constexpr std::uint32_t kWidth1 = 0x40000000;

struct RuneRange {
    int count;
    void* ranges;
};

struct RuneLocale {
    char magic[8];
    char encoding[32];
    void* get_rune;
    void* put_rune;
    std::int32_t invalid_rune;
    std::uint32_t runetype[256];
    std::int32_t maplower[256];
    std::int32_t mapupper[256];
    RuneRange runetype_ext;
    RuneRange maplower_ext;
    RuneRange mapupper_ext;
    void* variable;
    int variable_length;
    int class_count;
    void* classes;
};
// RobloxPlayer's inline isupper() reads 0x3c(%rcx,%rax,4).
static_assert(offsetof(RuneLocale, runetype) == 0x3c);
static_assert(offsetof(RuneLocale, maplower) == 0x43c);
static_assert(offsetof(RuneLocale, runetype_ext) == 0xc40);
static_assert(sizeof(RuneLocale) == 0xc88);

std::uint32_t classify(int c) {
    if (c < 0 || c > 127) return 0;
    if (c == ' ') return kSpace | kBlank | kPrint | kWidth1;
    if (c == '\t') return kSpace | kBlank | kControl;
    if (c >= '\n' && c <= '\r') return kSpace | kControl;
    if (c < 32 || c == 127) return kControl;
    std::uint32_t bits = kGraph | kPrint | kWidth1;
    if (c >= '0' && c <= '9') return bits | kDigit | kHex | static_cast<std::uint32_t>(c - '0');
    if (c >= 'A' && c <= 'Z') {
        bits |= kAlpha | kUpper;
        if (c <= 'F') bits |= kHex | static_cast<std::uint32_t>(c - 'A' + 10);
        return bits;
    }
    if (c >= 'a' && c <= 'z') {
        bits |= kAlpha | kLower;
        if (c <= 'f') bits |= kHex | static_cast<std::uint32_t>(c - 'a' + 10);
        return bits;
    }
    return bits | kPunct;
}

RuneLocale make_c_locale() {
    RuneLocale locale{};
    std::memcpy(locale.magic, "RuneMagA", 8);
    std::memcpy(locale.encoding, "NONE", 4);
    locale.invalid_rune = 0xfffd;
    for (int c = 0; c < 256; ++c) {
        const auto i = static_cast<std::size_t>(c);
        locale.runetype[i] = classify(c);
        locale.maplower[i] = c >= 'A' && c <= 'Z' ? c + 32 : c;
        locale.mapupper[i] = c >= 'a' && c <= 'z' ? c - 32 : c;
    }
    return locale;
}

RuneLocale default_rune_locale = make_c_locale();

int maskrune(int c, unsigned long mask) {
    if (c < 0 || c > 255) return 0;
    return static_cast<int>(default_rune_locale.runetype[static_cast<std::size_t>(c)] & mask);
}

int to_lower(int c) { return c < 0 || c > 255 ? c : default_rune_locale.maplower[static_cast<std::size_t>(c)]; }

int to_upper(int c) { return c < 0 || c > 255 ? c : default_rune_locale.mapupper[static_cast<std::size_t>(c)]; }

}

void register_ctype(loader::HostLibrary& library) {
    define(library, "__DefaultRuneLocale", &default_rune_locale);
    define(library, "___maskrune", &maskrune);
    define(library, "___tolower", &to_lower);
    define(library, "___toupper", &to_upper);
}

}
