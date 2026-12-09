// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Not a patch: finds a byte pattern in the client's code. A pattern that matches twice counts as
// not found, so a patch never lands on a guess.

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>

#include "patches/patches.h"

namespace nightcap::run {

bool matches(std::span<const std::int16_t> pattern, const unsigned char* code) {
    return std::equal(pattern.begin(), pattern.end(), code,
                      [](std::int16_t want, unsigned char have) { return want == kAnyByte || want == have; });
}

std::optional<std::size_t> find_unique(std::span<const unsigned char> code, std::span<const std::int16_t> pattern) {
    std::size_t run_start = 0, run_size = 0;
    for (std::size_t start = 0; start < pattern.size();) {
        std::size_t end = start;
        while (end < pattern.size() && pattern[end] != kAnyByte) ++end;
        if (end - start > run_size) run_start = start, run_size = end - start;
        start = end + 1;
    }
    if (run_size == 0 || code.size() < pattern.size()) return std::nullopt;
    std::array<unsigned char, 64> needle{};
    run_size = std::min(run_size, needle.size());
    std::copy_n(pattern.begin() + static_cast<std::ptrdiff_t>(run_start), run_size, needle.begin());

    std::optional<std::size_t> found;
    const std::size_t last = code.size() - pattern.size();
    for (std::size_t at = run_start; at <= last + run_start; ++at) {
        const void* hit = memmem(code.data() + at, last + run_start - at + run_size, needle.data(), run_size);
        if (hit == nullptr) break;
        at = static_cast<std::size_t>(static_cast<const unsigned char*>(hit) - code.data());
        if (!matches(pattern, code.data() + at - run_start)) continue;
        if (found) return std::nullopt;
        found = at - run_start;
    }
    return found;
}

const unsigned char* rel32_target(const unsigned char* instruction, std::size_t operand, std::size_t length) {
    return instruction + length + read_at<std::int32_t>(instruction + operand);
}

unsigned char* inside(std::span<unsigned char> text, const unsigned char* address, std::size_t size) {
    if (address < text.data() || size > text.size() || address > text.data() + (text.size() - size)) return nullptr;
    return text.data() + (address - text.data());
}

bool names_string(std::span<const unsigned char> strings, const unsigned char* at, std::string_view text) {
    if (at < strings.data() || at >= strings.data() + strings.size()) return false;
    const auto room = static_cast<std::size_t>(strings.data() + strings.size() - at);
    return room > text.size() && std::memcmp(at, text.data(), text.size()) == 0 && at[text.size()] == 0;
}

const unsigned char* unique_string(std::span<unsigned char> strings, std::string_view text) {
    const unsigned char* found = nullptr;
    const unsigned char* const end = strings.data() + strings.size();
    for (const unsigned char* at = strings.data(); at + text.size() < end;) {
        const auto* hit =
            static_cast<const unsigned char*>(memmem(at, static_cast<std::size_t>(end - at), text.data(), text.size()));
        if (hit == nullptr || hit + text.size() >= end) break;
        at = hit + 1;
        if (hit[text.size()] != 0 || (hit != strings.data() && hit[-1] != 0)) continue;
        if (found != nullptr) return nullptr;
        found = hit;
    }
    return found;
}

}
