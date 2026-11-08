// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// Mach-O on-disk constants. Values follow Apple's published Mach-O format
// (mach-o/loader.h, mach-o/fat.h, mach-o/nlist.h); names are our own.

#pragma once

#include <cstdint>

namespace nightcap::macho {

inline constexpr std::uint32_t kMagic64 = 0xfeedfacf;
inline constexpr std::uint32_t kMagic32 = 0xfeedface;
// Universal-binary headers are big-endian.
inline constexpr std::uint32_t kFatMagic = 0xcafebabe;
inline constexpr std::uint32_t kFatMagic64 = 0xcafebabf;

enum class CpuType : std::uint32_t {
  kX86_64 = 0x01000007,
  kArm64 = 0x0100000c,
};

enum class FileType : std::uint32_t {
  kObject = 0x1,
  kExecute = 0x2,
  kDylib = 0x6,
  kDylinker = 0x7,
  kBundle = 0x8,
};

namespace header_flag {
inline constexpr std::uint32_t kNoUndefs = 0x1;
inline constexpr std::uint32_t kDyldLink = 0x4;
inline constexpr std::uint32_t kTwoLevel = 0x80;
inline constexpr std::uint32_t kWeakDefines = 0x8000;
inline constexpr std::uint32_t kBindsToWeak = 0x10000;
inline constexpr std::uint32_t kPie = 0x200000;
inline constexpr std::uint32_t kHasTlvDescriptors = 0x800000;
}

namespace load_command {
inline constexpr std::uint32_t kRequiresDyld = 0x80000000;
inline constexpr std::uint32_t kSymtab = 0x2;
inline constexpr std::uint32_t kDysymtab = 0xb;
inline constexpr std::uint32_t kLoadDylib = 0xc;
inline constexpr std::uint32_t kIdDylib = 0xd;
inline constexpr std::uint32_t kLoadDylinker = 0xe;
inline constexpr std::uint32_t kLoadWeakDylib = 0x18 | kRequiresDyld;
inline constexpr std::uint32_t kSegment64 = 0x19;
inline constexpr std::uint32_t kUuid = 0x1b;
inline constexpr std::uint32_t kRpath = 0x1c | kRequiresDyld;
inline constexpr std::uint32_t kCodeSignature = 0x1d;
inline constexpr std::uint32_t kReexportDylib = 0x1f | kRequiresDyld;
inline constexpr std::uint32_t kLazyLoadDylib = 0x20;
inline constexpr std::uint32_t kDyldInfo = 0x22;
inline constexpr std::uint32_t kDyldInfoOnly = 0x22 | kRequiresDyld;
inline constexpr std::uint32_t kLoadUpwardDylib = 0x23 | kRequiresDyld;
inline constexpr std::uint32_t kVersionMinMacosx = 0x24;
inline constexpr std::uint32_t kFunctionStarts = 0x26;
inline constexpr std::uint32_t kMain = 0x28 | kRequiresDyld;
inline constexpr std::uint32_t kDataInCode = 0x29;
inline constexpr std::uint32_t kSourceVersion = 0x2a;
inline constexpr std::uint32_t kBuildVersion = 0x32;
inline constexpr std::uint32_t kDyldExportsTrie = 0x33 | kRequiresDyld;
inline constexpr std::uint32_t kDyldChainedFixups = 0x34 | kRequiresDyld;
}

// Low byte of section_64.flags.
namespace section_type {
inline constexpr std::uint32_t kMask = 0xff;
inline constexpr std::uint32_t kRegular = 0x0;
inline constexpr std::uint32_t kZeroFill = 0x1;
inline constexpr std::uint32_t kNonLazySymbolPointers = 0x6;
inline constexpr std::uint32_t kLazySymbolPointers = 0x7;
inline constexpr std::uint32_t kSymbolStubs = 0x8;
inline constexpr std::uint32_t kModInitFuncPointers = 0x9;
inline constexpr std::uint32_t kModTermFuncPointers = 0xa;
inline constexpr std::uint32_t kThreadLocalRegular = 0x11;
inline constexpr std::uint32_t kThreadLocalZeroFill = 0x12;
inline constexpr std::uint32_t kThreadLocalVariables = 0x13;
inline constexpr std::uint32_t kThreadLocalVariablePointers = 0x14;
inline constexpr std::uint32_t kThreadLocalInitFunctionPointers = 0x15;
inline constexpr std::uint32_t kInitFuncOffsets = 0x16;
}

namespace segment_flag {
inline constexpr std::uint32_t kReadOnlyAfterFixups = 0x10;
}

namespace protection {
inline constexpr std::uint32_t kRead = 0x1;
inline constexpr std::uint32_t kWrite = 0x2;
inline constexpr std::uint32_t kExecute = 0x4;
}

namespace symbol_type {
inline constexpr std::uint8_t kStab = 0xe0;
inline constexpr std::uint8_t kPrivateExternal = 0x10;
inline constexpr std::uint8_t kTypeMask = 0x0e;
inline constexpr std::uint8_t kExternal = 0x01;
inline constexpr std::uint8_t kUndefined = 0x0;
inline constexpr std::uint8_t kAbsolute = 0x2;
inline constexpr std::uint8_t kSection = 0xe;
inline constexpr std::uint8_t kIndirect = 0xa;
}

// Opcode streams referenced by LC_DYLD_INFO(_ONLY).
namespace rebase_opcode {
inline constexpr std::uint8_t kOpcodeMask = 0xf0;
inline constexpr std::uint8_t kImmediateMask = 0x0f;
inline constexpr std::uint8_t kDone = 0x00;
inline constexpr std::uint8_t kSetTypeImm = 0x10;
inline constexpr std::uint8_t kSetSegmentAndOffsetUleb = 0x20;
inline constexpr std::uint8_t kAddAddrUleb = 0x30;
inline constexpr std::uint8_t kAddAddrImmScaled = 0x40;
inline constexpr std::uint8_t kDoRebaseImmTimes = 0x50;
inline constexpr std::uint8_t kDoRebaseUlebTimes = 0x60;
inline constexpr std::uint8_t kDoRebaseAddAddrUleb = 0x70;
inline constexpr std::uint8_t kDoRebaseUlebTimesSkippingUleb = 0x80;
}

namespace bind_opcode {
inline constexpr std::uint8_t kOpcodeMask = 0xf0;
inline constexpr std::uint8_t kImmediateMask = 0x0f;
inline constexpr std::uint8_t kDone = 0x00;
inline constexpr std::uint8_t kSetDylibOrdinalImm = 0x10;
inline constexpr std::uint8_t kSetDylibOrdinalUleb = 0x20;
inline constexpr std::uint8_t kSetDylibSpecialImm = 0x30;
inline constexpr std::uint8_t kSetSymbolTrailingFlagsImm = 0x40;
inline constexpr std::uint8_t kSetTypeImm = 0x50;
inline constexpr std::uint8_t kSetAddendSleb = 0x60;
inline constexpr std::uint8_t kSetSegmentAndOffsetUleb = 0x70;
inline constexpr std::uint8_t kAddAddrUleb = 0x80;
inline constexpr std::uint8_t kDoBind = 0x90;
inline constexpr std::uint8_t kDoBindAddAddrUleb = 0xa0;
inline constexpr std::uint8_t kDoBindAddAddrImmScaled = 0xb0;
inline constexpr std::uint8_t kDoBindUlebTimesSkippingUleb = 0xc0;
inline constexpr std::uint8_t kThreaded = 0xd0;
}

namespace bind_symbol_flag {
inline constexpr std::uint8_t kWeakImport = 0x1;
inline constexpr std::uint8_t kNonWeakDefinition = 0x8;
}

namespace export_flag {
inline constexpr std::uint64_t kKindMask = 0x03;
inline constexpr std::uint64_t kKindRegular = 0x00;
inline constexpr std::uint64_t kKindThreadLocal = 0x01;
inline constexpr std::uint64_t kKindAbsolute = 0x02;
inline constexpr std::uint64_t kWeakDefinition = 0x04;
inline constexpr std::uint64_t kReexport = 0x08;
inline constexpr std::uint64_t kStubAndResolver = 0x10;
}

}  // namespace nightcap::macho
