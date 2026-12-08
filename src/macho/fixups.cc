// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/macho/fixups.h"

#include <algorithm>
#include <cstdint>
#include <string>

#include "byte_reader.h"

namespace nightcap::macho {
namespace {

using detail::ByteReader;

constexpr std::uint64_t kPointerSize = 8;

// Resolves (segment, offset) to an address, rejecting anything outside the
// segment. Every emitted fixup goes through here.
Result<std::uint64_t> fixup_address(const Image& image, std::uint64_t segment_index, std::uint64_t offset,
                                    const ByteReader& stream) {
    if (segment_index >= image.segments.size()) {
        return fail(stream.where() + ": segment index " + std::to_string(segment_index) + " does not exist");
    }
    const Segment& segment = image.segments[segment_index];
    if (segment.vm_size < kPointerSize || offset > segment.vm_size - kPointerSize) {
        return fail(stream.where() + ": offset " + std::to_string(offset) + " is outside segment " + segment.name);
    }
    return segment.vm_address + offset;
}

Result<FixupType> fixup_type(std::uint8_t value, const ByteReader& stream) {
    if (value < 1 || value > 3) {
        return fail(stream.where() + ": unknown fixup type " + std::to_string(value));
    }
    return static_cast<FixupType>(value);
}

Result<std::span<const std::byte>> stream_bytes(const Image& image, FileRange range) {
    if (range.empty()) return std::span<const std::byte>{};
    return image.file_bytes(range);
}

// A stream never fixes up more pointers than the mapped segments hold. This bounds repeat
// counts whose skip wraps the offset back inside a segment, which the address check can't.
std::uint64_t pointer_slots(const Image& image) {
    std::uint64_t slots = 0;
    for (const Segment& segment : image.segments) {
        if (segment.initial_protection == 0) continue;
        slots += std::min(segment.vm_size / kPointerSize, UINT64_MAX - slots);
    }
    return slots;
}

}  // namespace

Result<std::vector<Rebase>> decode_rebases(const Image& image) {
    if (!image.dyld_info) return std::vector<Rebase>{};
    NIGHTCAP_TRY(bytes, stream_bytes(image, image.dyld_info->rebase));
    ByteReader r(bytes, "rebase opcodes");

    std::vector<Rebase> rebases;
    FixupType type = FixupType::kPointer;
    std::uint64_t segment = 0;
    std::uint64_t offset = 0;
    bool have_segment = false;
    const std::uint64_t slots = pointer_slots(image);

    const auto emit = [&]() -> Result<void> {
        if (!have_segment) return fail(r.where() + ": rebase before a segment was set");
        if (rebases.size() >= slots) return fail(r.where() + ": more rebases than the image has pointers");
        NIGHTCAP_TRY(address, fixup_address(image, segment, offset, r));
        rebases.push_back(Rebase{address, type});
        return {};
    };

    using namespace rebase_opcode;
    while (!r.at_end()) {
        NIGHTCAP_TRY(byte, r.u8());
        const std::uint8_t opcode = byte & kOpcodeMask;
        const std::uint8_t immediate = byte & kImmediateMask;
        switch (opcode) {
        case kDone: return rebases;
        case kSetTypeImm: {
            NIGHTCAP_TRY(value, fixup_type(immediate, r));
            type = value;
            break;
        }
        case kSetSegmentAndOffsetUleb: {
            NIGHTCAP_TRY(value, r.uleb128());
            segment = immediate;
            offset = value;
            have_segment = true;
            break;
        }
        case kAddAddrUleb: {
            NIGHTCAP_TRY(value, r.uleb128());
            offset += value;
            break;
        }
        case kAddAddrImmScaled: offset += immediate * kPointerSize; break;
        case kDoRebaseImmTimes:
            for (std::uint8_t i = 0; i < immediate; ++i) {
                NIGHTCAP_TRY_VOID(emit());
                offset += kPointerSize;
            }
            break;
        case kDoRebaseUlebTimes: {
            NIGHTCAP_TRY(count, r.uleb128());
            for (std::uint64_t i = 0; i < count; ++i) {
                NIGHTCAP_TRY_VOID(emit());
                offset += kPointerSize;
            }
            break;
        }
        case kDoRebaseAddAddrUleb: {
            NIGHTCAP_TRY(skip, r.uleb128());
            NIGHTCAP_TRY_VOID(emit());
            offset += skip + kPointerSize;
            break;
        }
        case kDoRebaseUlebTimesSkippingUleb: {
            NIGHTCAP_TRY(count, r.uleb128());
            NIGHTCAP_TRY(skip, r.uleb128());
            for (std::uint64_t i = 0; i < count; ++i) {
                NIGHTCAP_TRY_VOID(emit());
                offset += skip + kPointerSize;
            }
            break;
        }
        default: return fail(r.where() + ": unknown rebase opcode " + std::to_string(byte));
        }
    }
    return rebases;
}

Result<BindTable> decode_binds(const Image& image, BindKind kind) {
    BindTable table;
    if (!image.dyld_info) return table;
    const FileRange range = kind == BindKind::kRegular ? image.dyld_info->bind
                            : kind == BindKind::kLazy  ? image.dyld_info->lazy_bind
                                                       : image.dyld_info->weak_bind;
    NIGHTCAP_TRY(bytes, stream_bytes(image, range));
    ByteReader r(bytes, kind == BindKind::kRegular ? "bind opcodes"
                        : kind == BindKind::kLazy  ? "lazy bind opcodes"
                                                   : "weak bind opcodes");

    int ordinal = kind == BindKind::kWeak ? kOrdinalWeakLookup : 0;
    std::string symbol;
    std::uint8_t symbol_flags = 0;
    FixupType type = FixupType::kPointer;
    std::int64_t addend = 0;
    std::uint64_t segment = 0;
    std::uint64_t offset = 0;
    bool have_segment = false;
    std::size_t entry_start = 0;
    const std::uint64_t slots = pointer_slots(image);

    const auto emit = [&]() -> Result<void> {
        if (!have_segment) return fail(r.where() + ": bind before a segment was set");
        if (table.binds.size() >= slots) return fail(r.where() + ": more binds than the image has pointers");
        if (symbol.empty()) return fail(r.where() + ": bind without a symbol");
        NIGHTCAP_TRY(address, fixup_address(image, segment, offset, r));
        Bind bind;
        bind.address = address;
        bind.symbol = symbol;
        bind.library_ordinal = ordinal;
        bind.addend = addend;
        bind.type = type;
        bind.kind = kind;
        bind.weak_import = (symbol_flags & bind_symbol_flag::kWeakImport) != 0;
        bind.lazy_offset = static_cast<std::uint32_t>(entry_start);
        table.binds.push_back(std::move(bind));
        return {};
    };

    using namespace bind_opcode;
    while (!r.at_end()) {
        NIGHTCAP_TRY(byte, r.u8());
        const std::uint8_t opcode = byte & kOpcodeMask;
        const std::uint8_t immediate = byte & kImmediateMask;
        switch (opcode) {
        case kDone:
            // The lazy stream is a run of independent entries, each ending in
            // DONE; the others end at their first DONE.
            if (kind != BindKind::kLazy) return table;
            entry_start = r.position();
            break;
        case kSetDylibOrdinalImm: ordinal = immediate; break;
        case kSetDylibOrdinalUleb: {
            NIGHTCAP_TRY(value, r.uleb128());
            if (value > 0xffff) return fail(r.where() + ": dylib ordinal out of range");
            ordinal = static_cast<int>(value);
            break;
        }
        case kSetDylibSpecialImm:
            // Special ordinals are stored as the low nibble of a negative number.
            ordinal = immediate == 0 ? 0 : static_cast<int>(static_cast<std::int8_t>(kOpcodeMask | immediate));
            break;
        case kSetSymbolTrailingFlagsImm: {
            NIGHTCAP_TRY(name, r.cstring());
            symbol = std::string(name);
            symbol_flags = immediate;
            if (kind == BindKind::kWeak && (immediate & bind_symbol_flag::kNonWeakDefinition) != 0) {
                table.strong_definitions.push_back(symbol);
            }
            break;
        }
        case kSetTypeImm: {
            NIGHTCAP_TRY(value, fixup_type(immediate, r));
            type = value;
            break;
        }
        case kSetAddendSleb: {
            NIGHTCAP_TRY(value, r.sleb128());
            addend = value;
            break;
        }
        case kSetSegmentAndOffsetUleb: {
            NIGHTCAP_TRY(value, r.uleb128());
            segment = immediate;
            offset = value;
            have_segment = true;
            break;
        }
        case kAddAddrUleb: {
            NIGHTCAP_TRY(value, r.uleb128());
            offset += value;  // wraps for negative deltas, as in dyld
            break;
        }
        case kDoBind:
            NIGHTCAP_TRY_VOID(emit());
            offset += kPointerSize;
            break;
        case kDoBindAddAddrUleb: {
            NIGHTCAP_TRY(skip, r.uleb128());
            NIGHTCAP_TRY_VOID(emit());
            offset += skip + kPointerSize;
            break;
        }
        case kDoBindAddAddrImmScaled:
            NIGHTCAP_TRY_VOID(emit());
            offset += immediate * kPointerSize + kPointerSize;
            break;
        case kDoBindUlebTimesSkippingUleb: {
            NIGHTCAP_TRY(count, r.uleb128());
            NIGHTCAP_TRY(skip, r.uleb128());
            for (std::uint64_t i = 0; i < count; ++i) {
                NIGHTCAP_TRY_VOID(emit());
                offset += skip + kPointerSize;
            }
            break;
        }
        case kThreaded: return fail(r.where() + ": threaded binds (arm64e) are not supported");
        default: return fail(r.where() + ": unknown bind opcode " + std::to_string(byte));
        }
    }
    return table;
}

}  // namespace nightcap::macho
