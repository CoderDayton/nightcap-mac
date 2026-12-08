// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/macho/exports.h"

#include <string>
#include <unordered_set>
#include <utility>

#include "byte_reader.h"

namespace nightcap::macho {

Result<std::vector<Export>> decode_exports(const Image& image) {
    FileRange range = image.exports_trie;
    if (range.empty() && image.dyld_info) range = image.dyld_info->exports;
    if (range.empty()) return std::vector<Export>{};
    NIGHTCAP_TRY(trie, image.file_bytes(range));

    std::vector<Export> exports;
    // The trie is a tree: a node reached twice means a cycle or shared node,
    // either of which would loop forever in a naive walk.
    std::unordered_set<std::uint64_t> visited;
    std::vector<std::pair<std::uint64_t, std::string>> pending{{0, std::string()}};

    while (!pending.empty()) {
        auto [node, prefix] = std::move(pending.back());
        pending.pop_back();
        if (!visited.insert(node).second) {
            return fail("export trie node " + std::to_string(node) + " is reached twice");
        }

        detail::ByteReader r(trie, "export trie");
        NIGHTCAP_TRY_VOID(r.seek(static_cast<std::size_t>(node)));
        NIGHTCAP_TRY(terminal_size, r.uleb128());
        const std::size_t children_at = r.position() + static_cast<std::size_t>(terminal_size);
        if (terminal_size > trie.size() - r.position()) {
            return fail(r.where() + ": terminal info runs past end of trie");
        }

        if (terminal_size > 0) {
            Export entry;
            entry.name = prefix;
            NIGHTCAP_TRY(flags, r.uleb128());
            switch (flags & export_flag::kKindMask) {
            case export_flag::kKindRegular: entry.kind = ExportKind::kRegular; break;
            case export_flag::kKindThreadLocal: entry.kind = ExportKind::kThreadLocal; break;
            case export_flag::kKindAbsolute: entry.kind = ExportKind::kAbsolute; break;
            default: return fail(r.where() + ": unknown export kind for " + prefix);
            }
            entry.weak_definition = (flags & export_flag::kWeakDefinition) != 0;
            if ((flags & export_flag::kReexport) != 0) {
                NIGHTCAP_TRY(ordinal, r.uleb128());
                NIGHTCAP_TRY(imported, r.cstring());
                if (ordinal > 0xffff) return fail(r.where() + ": re-export ordinal out of range");
                entry.reexport = Reexport{static_cast<int>(ordinal), std::string(imported)};
            } else {
                NIGHTCAP_TRY(address, r.uleb128());
                entry.address = address;
                if ((flags & export_flag::kStubAndResolver) != 0) {
                    NIGHTCAP_TRY(resolver, r.uleb128());
                    entry.resolver = resolver;
                }
            }
            exports.push_back(std::move(entry));
        }

        NIGHTCAP_TRY_VOID(r.seek(children_at));
        NIGHTCAP_TRY(child_count, r.u8());
        for (std::uint8_t i = 0; i < child_count; ++i) {
            NIGHTCAP_TRY(edge, r.cstring());
            NIGHTCAP_TRY(child, r.uleb128());
            if (child >= trie.size()) return fail(r.where() + ": child node offset past end of trie");
            pending.emplace_back(child, prefix + std::string(edge));
        }
    }
    return exports;
}

}  // namespace nightcap::macho
