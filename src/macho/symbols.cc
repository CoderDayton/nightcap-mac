// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <string>

#include "byte_reader.h"
#include "nightcap/macho/image.h"

namespace nightcap::macho {

Result<std::vector<Symbol>> read_symbols(const Image& image) {
    if (!image.symbol_table) return std::vector<Symbol>{};
    const SymbolTableInfo& table = *image.symbol_table;

    constexpr std::uint32_t kEntrySize = 16;
    if (table.symbols.size > (image.bytes.size() / kEntrySize)) {
        return fail("symbol table count " + std::to_string(table.symbols.size) + " is larger than the file");
    }
    auto entries = image.file_bytes(FileRange{table.symbols.offset, table.symbols.size * kEntrySize});
    if (!entries) return std::unexpected(entries.error());
    auto strings = image.file_bytes(table.strings);
    if (!strings) return std::unexpected(strings.error());

    detail::ByteReader r(*entries, "symbol table");
    std::vector<Symbol> symbols;
    symbols.reserve(table.symbols.size);
    for (std::uint32_t i = 0; i < table.symbols.size; ++i) {
        auto name_offset = r.u32();
        auto type = r.u8();
        auto section = r.u8();
        auto description = r.u16();
        auto value = r.u64();
        if (!name_offset || !type || !section || !description || !value) {
            return fail("symbol table entry " + std::to_string(i) + " is truncated");
        }
        if ((*type & symbol_type::kStab) != 0) continue;

        detail::ByteReader names(*strings, "string table");
        if (auto seek = names.seek(*name_offset); !seek) {
            return fail("symbol " + std::to_string(i) + ": name offset outside string table");
        }
        auto name = names.cstring();
        if (!name) return std::unexpected(name.error());
        symbols.push_back(Symbol{std::string(*name), *type, *section, *description, *value});
    }
    return symbols;
}

}  // namespace nightcap::macho
