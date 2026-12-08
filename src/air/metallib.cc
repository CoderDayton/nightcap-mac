// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/air/metallib.h"

#include <cstdint>
#include <cstring>
#include <optional>
#include <string_view>

namespace nightcap::air {
namespace {

// Header: "MTLB", 12 bytes of platform and version, the file size, then an
// (offset, size) pair for the function list, the public metadata, the
// private metadata and the bitcode.
constexpr std::size_t kHeaderSize = 0x58;
constexpr std::size_t kFunctionListPair = 0x18;
constexpr std::size_t kBitcodePair = 0x48;

template <typename T>
std::optional<T> ReadAt(std::span<const std::byte> data, std::uint64_t offset) {
    if (offset > data.size() || sizeof(T) > data.size() - offset) return std::nullopt;
    T value;
    std::memcpy(&value, data.data() + offset, sizeof(T));
    return value;
}

std::optional<std::span<const std::byte>> Slice(std::span<const std::byte> data, std::uint64_t offset,
                                                std::uint64_t size) {
    if (offset > data.size() || size > data.size() - offset) return std::nullopt;
    return data.subspan(offset, size);
}

std::string At(std::uint64_t offset) { return " at offset " + std::to_string(offset); }

// One function's tags: a 4-byte name, a u16 length and that many bytes,
// ended by "ENDT".
Result<LibraryFunction> ReadFunction(std::span<const std::byte> entry, std::uint64_t entry_offset,
                                     std::span<const std::byte> bitcode) {
    LibraryFunction function;
    std::optional<std::uint64_t> bitcode_offset, bitcode_size;
    bool typed = false;
    std::uint64_t at = 4;
    for (;;) {
        const auto name = Slice(entry, at, 4);
        if (!name) return fail("metallib function tag is truncated" + At(entry_offset + at));
        const std::string_view tag(reinterpret_cast<const char*>(name->data()), 4);
        if (tag == "ENDT") break;
        const auto length = ReadAt<std::uint16_t>(entry, at + 4);
        const auto body = length ? Slice(entry, at + 6, *length) : std::nullopt;
        if (!body) return fail("metallib function tag " + std::string(tag) + " is truncated" + At(entry_offset + at));
        if (tag == "NAME") {
            const std::string_view text(reinterpret_cast<const char*>(body->data()), body->size());
            function.name = std::string(text.substr(0, text.find('\0')));
        } else if (tag == "TYPE") {
            const auto type = ReadAt<std::uint8_t>(*body, 0);
            if (!type || *type > 2) return fail("metallib function has an unknown type" + At(entry_offset + at));
            function.stage = static_cast<Stage>(*type);
            typed = true;
        } else if (tag == "OFFT") {
            // Offsets into the public metadata, the private metadata and the bitcode.
            bitcode_offset = ReadAt<std::uint64_t>(*body, 16);
        } else if (tag == "MDSZ") {
            bitcode_size = ReadAt<std::uint64_t>(*body, 0);
        }
        at += 6u + *length;
    }
    if (function.name.empty() || !typed || !bitcode_offset || !bitcode_size) {
        return fail("metallib function lacks a name, type or bitcode" + At(entry_offset));
    }
    const auto code = Slice(bitcode, *bitcode_offset, *bitcode_size);
    if (!code) return fail("metallib function " + function.name + " has bitcode outside the file");
    function.bitcode = *code;
    return function;
}

}  // namespace

Result<std::vector<LibraryFunction>> ReadMetallib(std::span<const std::byte> data) {
    if (data.size() < kHeaderSize || std::memcmp(data.data(), "MTLB", 4) != 0) return fail("not a metallib");
    const auto section = [&](std::size_t pair) {
        return Slice(data, *ReadAt<std::uint64_t>(data, pair), *ReadAt<std::uint64_t>(data, pair + 8));
    };
    const auto bitcode = section(kBitcodePair);
    // The list's size leaves out its own 4-byte count.
    const std::uint64_t list_offset = *ReadAt<std::uint64_t>(data, kFunctionListPair);
    const auto list = Slice(data, list_offset, *ReadAt<std::uint64_t>(data, kFunctionListPair + 8) + 4);
    if (!bitcode || !list) return fail("metallib sections lie outside the file");

    const std::uint32_t count = *ReadAt<std::uint32_t>(*list, 0);
    std::vector<LibraryFunction> functions;
    std::uint64_t at = 4;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto size = ReadAt<std::uint32_t>(*list, at);
        const auto entry = size && *size >= 4 ? Slice(*list, at, *size) : std::nullopt;
        if (!entry) return fail("metallib function entry is truncated" + At(list_offset + at));
        NIGHTCAP_TRY(function, ReadFunction(*entry, list_offset + at, *bitcode));
        functions.push_back(std::move(function));
        at += *size;
    }
    return functions;
}

}  // namespace nightcap::air
