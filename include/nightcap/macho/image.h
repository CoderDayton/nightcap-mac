// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/macho/format.h"

namespace nightcap::macho {

struct Section {
    std::string segment_name;
    std::string name;
    std::uint64_t address = 0;
    std::uint64_t size = 0;
    std::uint32_t file_offset = 0;
    std::uint32_t alignment_log2 = 0;
    std::uint32_t flags = 0;
    std::uint32_t reserved1 = 0;  // indirect symbol index for stubs and pointer sections
    std::uint32_t reserved2 = 0;  // stub size for __stubs

    std::uint32_t type() const { return flags & section_type::kMask; }
};

struct Segment {
    std::string name;
    std::uint64_t vm_address = 0;
    std::uint64_t vm_size = 0;
    std::uint64_t file_offset = 0;
    std::uint64_t file_size = 0;
    std::uint32_t max_protection = 0;
    std::uint32_t initial_protection = 0;
    std::uint32_t flags = 0;
    std::vector<Section> sections;
};

enum class DylibKind { kLoad, kWeak, kReexport, kLazy, kUpward };

// A dependency from LC_LOAD_DYLIB and friends. Bind ordinal N refers to
// dylibs[N - 1], in load-command order.
struct DylibReference {
    std::string path;
    DylibKind kind = DylibKind::kLoad;
    std::uint32_t current_version = 0;
    std::uint32_t compatibility_version = 0;
};

struct FileRange {
    std::uint32_t offset = 0;
    std::uint32_t size = 0;

    bool empty() const { return size == 0; }
};

struct DyldInfo {
    FileRange rebase;
    FileRange bind;
    FileRange weak_bind;
    FileRange lazy_bind;
    FileRange exports;
};

struct EntryPoint {
    std::uint64_t file_offset = 0;  // of the entry function, from the start of the image
    std::uint64_t stack_size = 0;
};

struct Version {
    std::uint32_t packed = 0;

    std::uint32_t major() const { return packed >> 16; }
    std::uint32_t minor() const { return (packed >> 8) & 0xff; }
    std::uint32_t patch() const { return packed & 0xff; }
};

struct SymbolTableInfo {
    FileRange symbols;  // size is the symbol count, not bytes
    FileRange strings;
};

struct DynamicSymbolTableInfo {
    std::uint32_t local_index = 0;
    std::uint32_t local_count = 0;
    std::uint32_t external_defined_index = 0;
    std::uint32_t external_defined_count = 0;
    std::uint32_t undefined_index = 0;
    std::uint32_t undefined_count = 0;
    FileRange indirect_symbols;  // size is the entry count, not bytes
};

// A parsed thin 64-bit Mach-O image. It points into the bytes it was parsed
// from, which must outlive it.
struct Image {
    std::span<const std::byte> bytes;

    CpuType cpu_type = CpuType::kX86_64;
    std::uint32_t cpu_subtype = 0;
    FileType file_type = FileType::kExecute;
    std::uint32_t flags = 0;

    std::vector<Segment> segments;
    std::vector<DylibReference> dylibs;
    std::vector<std::string> rpaths;
    std::optional<std::string> install_name;
    std::optional<std::string> dylinker;
    std::optional<EntryPoint> entry_point;
    std::optional<std::array<std::uint8_t, 16>> uuid;
    std::optional<Version> minimum_os;
    std::optional<Version> sdk;
    std::optional<DyldInfo> dyld_info;
    std::optional<SymbolTableInfo> symbol_table;
    std::optional<DynamicSymbolTableInfo> dynamic_symbol_table;
    FileRange exports_trie;
    FileRange chained_fixups;
    FileRange function_starts;
    FileRange code_signature;

    bool has_flag(std::uint32_t flag) const { return (flags & flag) != 0; }

    const Segment* find_segment(std::string_view name) const;
    const Section* find_section(std::string_view segment, std::string_view section) const;

    std::uint64_t preferred_base() const;

    Result<std::span<const std::byte>> file_bytes(FileRange range) const;
};

Result<Image> parse_image(std::span<const std::byte> bytes);

Result<std::span<const std::byte>> select_slice(std::span<const std::byte> bytes, CpuType cpu);

struct Symbol {
    std::string name;
    std::uint8_t type = 0;
    std::uint8_t section = 0;  // 1-based over all sections; 0 means none
    std::uint16_t description = 0;
    std::uint64_t value = 0;

    bool is_external() const { return (type & symbol_type::kExternal) != 0; }
    bool is_undefined() const {
        return (type & symbol_type::kStab) == 0 && (type & symbol_type::kTypeMask) == symbol_type::kUndefined;
    }
};

Result<std::vector<Symbol>> read_symbols(const Image& image);

}  // namespace nightcap::macho
