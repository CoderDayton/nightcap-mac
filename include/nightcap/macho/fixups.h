// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Decoders for the rebase and bind opcode streams of LC_DYLD_INFO(_ONLY).
// Addresses are the image's linked (unslid) vm addresses.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "nightcap/macho/image.h"
#include "nightcap/base/result.h"

namespace nightcap::macho {

enum class FixupType : std::uint8_t {
    kPointer = 1,
    kTextAbsolute32 = 2,
    kTextPcrel32 = 3,
};

struct Rebase {
    std::uint64_t address = 0;
    FixupType type = FixupType::kPointer;
};

// Library ordinals below 1 have special meanings.
inline constexpr int kOrdinalSelf = 0;
inline constexpr int kOrdinalMainExecutable = -1;
inline constexpr int kOrdinalFlatLookup = -2;
inline constexpr int kOrdinalWeakLookup = -3;

enum class BindKind { kRegular, kLazy, kWeak };

struct Bind {
    std::uint64_t address = 0;
    std::string symbol;
    int library_ordinal = 0;
    std::int64_t addend = 0;
    FixupType type = FixupType::kPointer;
    BindKind kind = BindKind::kRegular;
    bool weak_import = false;
    std::uint32_t lazy_offset = 0;
};

struct BindTable {
    std::vector<Bind> binds;
    // Weak table only: symbols this image defines strongly, which override
    // weak definitions elsewhere.
    std::vector<std::string> strong_definitions;
};

Result<std::vector<Rebase>> decode_rebases(const Image& image);
Result<BindTable> decode_binds(const Image& image, BindKind kind);

}  // namespace nightcap::macho
