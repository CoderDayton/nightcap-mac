// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace nightcap::test_support {

struct PlistDate {
    double since_2001;
};
using PlistValue = std::variant<std::string, std::u16string, std::int64_t, PlistDate>;

inline void PlistBytes(std::string& out, std::uint64_t value, int bytes) {
    for (int shift = (bytes - 1) * 8; shift >= 0; shift -= 8) out.push_back(static_cast<char>(value >> shift));
}

inline void PlistMarker(std::string& out, int type, std::size_t length) {
    out.push_back(static_cast<char>(type << 4 | static_cast<int>(std::min<std::size_t>(length, 15))));
    if (length >= 15) {
        out.push_back(0x11);
        PlistBytes(out, length, 2);
    }
}

// A binary property list holding one flat dictionary.
inline std::string BinaryPlist(const std::vector<std::pair<std::string, PlistValue>>& entries) {
    const std::size_t count = entries.size();
    std::string out = "bplist00";
    std::vector<std::size_t> offsets{out.size()};
    PlistMarker(out, 0xD, count);
    for (std::size_t i = 0; i < count * 2; ++i) PlistBytes(out, i + 1, 2);
    const auto write = [&](const PlistValue& value) {
        offsets.push_back(out.size());
        if (const auto* text = std::get_if<std::string>(&value)) {
            PlistMarker(out, 0x5, text->size());
            out += *text;
        } else if (const auto* wide = std::get_if<std::u16string>(&value)) {
            PlistMarker(out, 0x6, wide->size());
            for (const char16_t unit : *wide) PlistBytes(out, unit, 2);
        } else if (const auto* number = std::get_if<std::int64_t>(&value)) {
            out.push_back(0x13);
            PlistBytes(out, static_cast<std::uint64_t>(*number), 8);
        } else {
            out.push_back(0x33);
            PlistBytes(out, std::bit_cast<std::uint64_t>(std::get<PlistDate>(value).since_2001), 8);
        }
    };
    for (const auto& [key, value] : entries) write(key);
    for (const auto& [key, value] : entries) write(value);
    const std::size_t table = out.size();
    for (const std::size_t offset : offsets) PlistBytes(out, offset, 4);
    PlistBytes(out, 0, 6);
    PlistBytes(out, 4, 1);
    PlistBytes(out, 2, 1);
    PlistBytes(out, offsets.size(), 8);
    PlistBytes(out, 0, 8);
    PlistBytes(out, table, 8);
    return out;
}

}
