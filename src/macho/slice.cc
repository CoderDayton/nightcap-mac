// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <bit>
#include <string>

#include "byte_reader.h"
#include "nightcap/macho/image.h"

namespace nightcap::macho {

Result<std::span<const std::byte>> select_slice(std::span<const std::byte> bytes, CpuType cpu) {
    detail::ByteReader r(bytes, "universal header");
    auto magic = r.u32();
    if (!magic) return std::unexpected(magic.error());

    if (*magic == kMagic64) {
        auto cpu_type = r.u32();
        if (!cpu_type) return std::unexpected(cpu_type.error());
        if (static_cast<CpuType>(*cpu_type) != cpu) return fail("thin image is for a different CPU");
        return bytes;
    }

    const std::uint32_t fat_magic = std::byteswap(*magic);
    if (fat_magic != kFatMagic && fat_magic != kFatMagic64) return fail("not a Mach-O file");
    const bool wide = fat_magic == kFatMagic64;
    const std::size_t entry_size = wide ? 32 : 20;

    auto count = r.u32();
    if (!count) return std::unexpected(count.error());
    const std::uint32_t slices = std::byteswap(*count);
    if (slices > (bytes.size() - 8) / entry_size) {
        return fail("universal header lists " + std::to_string(slices) + " slices past end of file");
    }

    for (std::uint32_t i = 0; i < slices; ++i) {
        auto cpu_type = r.u32();
        auto cpu_subtype = r.u32();
        if (!cpu_type || !cpu_subtype) return fail("truncated universal slice entry");
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
        if (wide) {
            auto o = r.u64();
            auto s = r.u64();
            auto align = r.u32();
            auto reserved = r.u32();
            if (!o || !s || !align || !reserved) return fail("truncated universal slice entry");
            offset = std::byteswap(*o);
            size = std::byteswap(*s);
        } else {
            auto o = r.u32();
            auto s = r.u32();
            auto align = r.u32();
            if (!o || !s || !align) return fail("truncated universal slice entry");
            offset = std::byteswap(*o);
            size = std::byteswap(*s);
        }
        if (static_cast<CpuType>(std::byteswap(*cpu_type)) != cpu) continue;
        if (offset > bytes.size() || size > bytes.size() - offset) {
            return fail("universal slice " + std::to_string(i) + " runs past end of file");
        }
        return bytes.subspan(static_cast<std::size_t>(offset), static_cast<std::size_t>(size));
    }
    return fail("universal binary has no slice for the requested CPU");
}

}  // namespace nightcap::macho
