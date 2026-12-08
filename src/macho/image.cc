// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/macho/image.h"

#include <array>
#include <cstdio>
#include <string>

#include "byte_reader.h"

namespace nightcap::macho {
namespace {

using detail::ByteReader;

constexpr std::size_t kHeaderSize = 32;
constexpr std::size_t kSegmentCommandSize = 72;
constexpr std::size_t kSectionSize = 80;

std::string hex(std::uint64_t value) {
    char buffer[24];
    std::snprintf(buffer, sizeof buffer, "0x%llx", static_cast<unsigned long long>(value));
    return buffer;
}

// Fixed-size names (segname, sectname) are NUL-padded and may fill all 16 bytes.
std::string fixed_name(std::span<const std::byte> field) {
    std::size_t length = 0;
    while (length < field.size() && field[length] != std::byte{0}) ++length;
    return std::string(reinterpret_cast<const char*>(field.data()), length);
}

struct Command {
    std::uint32_t cmd;
    std::span<const std::byte> bytes;
    std::size_t file_offset;

    std::string where() const { return "load command " + hex(cmd) + " at " + hex(file_offset); }

    Result<void> require_size(std::size_t minimum) const {
        if (bytes.size() < minimum) {
            return fail(where() + ": cmdsize " + std::to_string(bytes.size()) + " is below " + std::to_string(minimum));
        }
        return {};
    }

    ByteReader reader() const {
        ByteReader r(bytes, where());
        (void)r.seek(8);
        return r;
    }

    // A string referenced by an lc_str offset from the start of the command.
    Result<std::string> string_at(std::uint32_t offset) const {
        if (offset < 8 || offset >= bytes.size()) {
            return fail(where() + ": string offset " + std::to_string(offset) + " is outside the command");
        }
        ByteReader r(bytes, where());
        (void)r.seek(offset);
        Result<std::string_view> text = r.cstring();
        if (!text) return std::unexpected(text.error());
        return std::string(*text);
    }
};

Result<void> parse_segment(const Command& command, Image& image) {
    NIGHTCAP_TRY_VOID(command.require_size(kSegmentCommandSize));
    Segment segment;
    segment.name = fixed_name(command.bytes.subspan(8, 16));
    ByteReader r = command.reader();
    NIGHTCAP_TRY_VOID(r.seek(24));
    NIGHTCAP_TRY(vm_address, r.u64());
    NIGHTCAP_TRY(vm_size, r.u64());
    NIGHTCAP_TRY(file_offset, r.u64());
    NIGHTCAP_TRY(file_size, r.u64());
    NIGHTCAP_TRY(max_protection, r.u32());
    NIGHTCAP_TRY(initial_protection, r.u32());
    NIGHTCAP_TRY(section_count, r.u32());
    NIGHTCAP_TRY(flags, r.u32());
    segment.vm_address = vm_address;
    segment.vm_size = vm_size;
    segment.file_offset = file_offset;
    segment.file_size = file_size;
    segment.max_protection = max_protection;
    segment.initial_protection = initial_protection;
    segment.flags = flags;

    if (file_size > 0 && (file_offset > image.bytes.size() || file_size > image.bytes.size() - file_offset)) {
        return fail(command.where() + ": segment " + segment.name + " file range runs past end of file");
    }
    if (file_size > vm_size) {
        return fail(command.where() + ": segment " + segment.name + " filesize exceeds vmsize");
    }
    const std::size_t available = (command.bytes.size() - kSegmentCommandSize) / kSectionSize;
    if (section_count > available) {
        return fail(command.where() + ": " + std::to_string(section_count) + " sections do not fit in cmdsize");
    }

    for (std::uint32_t i = 0; i < section_count; ++i) {
        const std::size_t at = kSegmentCommandSize + i * kSectionSize;
        Section section;
        section.name = fixed_name(command.bytes.subspan(at, 16));
        section.segment_name = fixed_name(command.bytes.subspan(at + 16, 16));
        ByteReader s(command.bytes, command.where());
        NIGHTCAP_TRY_VOID(s.seek(at + 32));
        NIGHTCAP_TRY(address, s.u64());
        NIGHTCAP_TRY(size, s.u64());
        NIGHTCAP_TRY(offset, s.u32());
        NIGHTCAP_TRY(alignment, s.u32());
        NIGHTCAP_TRY_VOID(s.seek(at + 64));
        NIGHTCAP_TRY(section_flags, s.u32());
        NIGHTCAP_TRY(reserved1, s.u32());
        NIGHTCAP_TRY(reserved2, s.u32());
        section.address = address;
        section.size = size;
        section.file_offset = offset;
        section.alignment_log2 = alignment;
        section.flags = section_flags;
        section.reserved1 = reserved1;
        section.reserved2 = reserved2;
        if (address < vm_address || size > vm_size || address - vm_address > vm_size - size) {
            return fail(command.where() + ": section " + section.name + " lies outside segment " + segment.name);
        }
        segment.sections.push_back(std::move(section));
    }
    image.segments.push_back(std::move(segment));
    return {};
}

Result<void> parse_dylib(const Command& command, Image& image, DylibKind kind) {
    NIGHTCAP_TRY_VOID(command.require_size(24));
    ByteReader r = command.reader();
    NIGHTCAP_TRY(name_offset, r.u32());
    NIGHTCAP_TRY(timestamp, r.u32());
    (void)timestamp;
    NIGHTCAP_TRY(current_version, r.u32());
    NIGHTCAP_TRY(compatibility_version, r.u32());
    NIGHTCAP_TRY(path, command.string_at(name_offset));
    if (command.cmd == load_command::kIdDylib) {
        image.install_name = std::move(path);
        return {};
    }
    image.dylibs.push_back(DylibReference{std::move(path), kind, current_version, compatibility_version});
    return {};
}

Result<FileRange> read_range(ByteReader& r) {
    NIGHTCAP_TRY(offset, r.u32());
    NIGHTCAP_TRY(size, r.u32());
    return FileRange{offset, size};
}

Result<void> parse_command(const Command& command, Image& image) {
    using namespace load_command;
    switch (command.cmd) {
    case kSegment64: return parse_segment(command, image);
    case kLoadDylib: return parse_dylib(command, image, DylibKind::kLoad);
    case kLoadWeakDylib: return parse_dylib(command, image, DylibKind::kWeak);
    case kReexportDylib: return parse_dylib(command, image, DylibKind::kReexport);
    case kLazyLoadDylib: return parse_dylib(command, image, DylibKind::kLazy);
    case kLoadUpwardDylib: return parse_dylib(command, image, DylibKind::kUpward);
    case kIdDylib: return parse_dylib(command, image, DylibKind::kLoad);
    case kRpath: {
        NIGHTCAP_TRY_VOID(command.require_size(12));
        ByteReader r = command.reader();
        NIGHTCAP_TRY(offset, r.u32());
        NIGHTCAP_TRY(path, command.string_at(offset));
        image.rpaths.push_back(std::move(path));
        return {};
    }
    case kLoadDylinker: {
        NIGHTCAP_TRY_VOID(command.require_size(12));
        ByteReader r = command.reader();
        NIGHTCAP_TRY(offset, r.u32());
        NIGHTCAP_TRY(path, command.string_at(offset));
        image.dylinker = std::move(path);
        return {};
    }
    case kMain: {
        NIGHTCAP_TRY_VOID(command.require_size(24));
        ByteReader r = command.reader();
        NIGHTCAP_TRY(entry_offset, r.u64());
        NIGHTCAP_TRY(stack_size, r.u64());
        image.entry_point = EntryPoint{entry_offset, stack_size};
        return {};
    }
    case kUuid: {
        NIGHTCAP_TRY_VOID(command.require_size(24));
        std::array<std::uint8_t, 16> uuid{};
        for (std::size_t i = 0; i < 16; ++i) uuid[i] = static_cast<std::uint8_t>(command.bytes[8 + i]);
        image.uuid = uuid;
        return {};
    }
    case kVersionMinMacosx: {
        NIGHTCAP_TRY_VOID(command.require_size(16));
        ByteReader r = command.reader();
        NIGHTCAP_TRY(version, r.u32());
        NIGHTCAP_TRY(sdk, r.u32());
        image.minimum_os = Version{version};
        image.sdk = Version{sdk};
        return {};
    }
    case kBuildVersion: {
        NIGHTCAP_TRY_VOID(command.require_size(24));
        ByteReader r = command.reader();
        NIGHTCAP_TRY(platform, r.u32());
        (void)platform;
        NIGHTCAP_TRY(minimum, r.u32());
        NIGHTCAP_TRY(sdk, r.u32());
        image.minimum_os = Version{minimum};
        image.sdk = Version{sdk};
        return {};
    }
    case kDyldInfo:
    case kDyldInfoOnly: {
        NIGHTCAP_TRY_VOID(command.require_size(48));
        ByteReader r = command.reader();
        DyldInfo info;
        for (FileRange* range : {&info.rebase, &info.bind, &info.weak_bind, &info.lazy_bind, &info.exports}) {
            NIGHTCAP_TRY(value, read_range(r));
            *range = value;
        }
        image.dyld_info = info;
        return {};
    }
    case kSymtab: {
        NIGHTCAP_TRY_VOID(command.require_size(24));
        ByteReader r = command.reader();
        NIGHTCAP_TRY(symbols, read_range(r));
        NIGHTCAP_TRY(strings, read_range(r));
        image.symbol_table = SymbolTableInfo{symbols, strings};
        return {};
    }
    case kDysymtab: {
        NIGHTCAP_TRY_VOID(command.require_size(80));
        ByteReader r = command.reader();
        DynamicSymbolTableInfo info;
        for (std::uint32_t* field :
             {&info.local_index, &info.local_count, &info.external_defined_index, &info.external_defined_count,
              &info.undefined_index, &info.undefined_count}) {
            NIGHTCAP_TRY(value, r.u32());
            *field = value;
        }
        NIGHTCAP_TRY_VOID(r.seek(56));
        NIGHTCAP_TRY(indirect, read_range(r));
        info.indirect_symbols = indirect;
        image.dynamic_symbol_table = info;
        return {};
    }
    case kDyldExportsTrie:
    case kDyldChainedFixups:
    case kFunctionStarts:
    case kCodeSignature: {
        NIGHTCAP_TRY_VOID(command.require_size(16));
        ByteReader r = command.reader();
        NIGHTCAP_TRY(range, read_range(r));
        if (command.cmd == kDyldExportsTrie) image.exports_trie = range;
        if (command.cmd == kDyldChainedFixups) image.chained_fixups = range;
        if (command.cmd == kFunctionStarts) image.function_starts = range;
        if (command.cmd == kCodeSignature) image.code_signature = range;
        return {};
    }
    default:
        // Unknown commands without the "required by dyld" bit can be ignored,
        // as dyld does. Required ones mean the image needs a feature we lack.
        if ((command.cmd & kRequiresDyld) != 0) {
            return fail(command.where() + ": unsupported required load command");
        }
        return {};
    }
}

}  // namespace

const Segment* Image::find_segment(std::string_view name) const {
    for (const Segment& segment : segments) {
        if (segment.name == name) return &segment;
    }
    return nullptr;
}

const Section* Image::find_section(std::string_view segment_name, std::string_view section_name) const {
    for (const Segment& segment : segments) {
        for (const Section& section : segment.sections) {
            if (section.segment_name == segment_name && section.name == section_name) return &section;
        }
    }
    return nullptr;
}

std::uint64_t Image::preferred_base() const {
    const Segment* text = find_segment("__TEXT");
    return text != nullptr ? text->vm_address : 0;
}

Result<std::span<const std::byte>> Image::file_bytes(FileRange range) const {
    if (range.offset > bytes.size() || range.size > bytes.size() - range.offset) {
        return fail("file range " + hex(range.offset) + "+" + hex(range.size) + " runs past end of file (" +
                    hex(bytes.size()) + ")");
    }
    return bytes.subspan(range.offset, range.size);
}

Result<Image> parse_image(std::span<const std::byte> bytes) {
    ByteReader header(bytes, "mach header");
    NIGHTCAP_TRY(magic, header.u32());
    if (magic == kMagic32) return fail("32-bit Mach-O images are not supported");
    if (magic != kMagic64) {
        if (magic == 0xbebafeca || magic == 0xbfbafeca) {
            return fail("universal binary: select a slice before parsing");
        }
        return fail("bad magic " + hex(magic));
    }
    Image image;
    image.bytes = bytes;
    NIGHTCAP_TRY(cpu_type, header.u32());
    NIGHTCAP_TRY(cpu_subtype, header.u32());
    NIGHTCAP_TRY(file_type, header.u32());
    NIGHTCAP_TRY(command_count, header.u32());
    NIGHTCAP_TRY(commands_size, header.u32());
    NIGHTCAP_TRY(flags, header.u32());
    image.cpu_type = static_cast<CpuType>(cpu_type);
    image.cpu_subtype = cpu_subtype;
    image.file_type = static_cast<FileType>(file_type);
    image.flags = flags;

    if (bytes.size() < kHeaderSize || commands_size > bytes.size() - kHeaderSize) {
        return fail("load commands (" + std::to_string(commands_size) + " bytes) run past end of file");
    }
    const std::span<const std::byte> commands = bytes.subspan(kHeaderSize, commands_size);
    std::size_t offset = 0;
    for (std::uint32_t i = 0; i < command_count; ++i) {
        ByteReader r(commands, "load commands");
        NIGHTCAP_TRY_VOID(r.seek(offset));
        NIGHTCAP_TRY(cmd, r.u32());
        NIGHTCAP_TRY(cmd_size, r.u32());
        if (cmd_size < 8 || cmd_size % 8 != 0 || cmd_size > commands.size() - offset) {
            return fail("load command " + std::to_string(i) + " at " + hex(kHeaderSize + offset) + ": bad cmdsize " +
                        std::to_string(cmd_size));
        }
        const Command command{cmd, commands.subspan(offset, cmd_size), kHeaderSize + offset};
        NIGHTCAP_TRY_VOID(parse_command(command, image));
        offset += cmd_size;
    }
    return image;
}

}  // namespace nightcap::macho
