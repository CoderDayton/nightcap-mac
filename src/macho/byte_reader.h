// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::macho::detail {

// Mach-O x86-64 and arm64 images are little-endian, and reads are plain memcpy.
static_assert(std::endian::native == std::endian::little, "Nightcap needs a little-endian host");

// Bounds-checked little-endian reader over a byte span. Every read fails
// cleanly at the end of the span; nothing reads past it.
class ByteReader {
public:
    explicit ByteReader(std::span<const std::byte> bytes, std::string_view what = "data")
        : bytes_(bytes), what_(what) {}

    std::size_t position() const { return position_; }
    std::size_t size() const { return bytes_.size(); }
    bool at_end() const { return position_ >= bytes_.size(); }

    Result<void> seek(std::size_t position) {
        if (position > bytes_.size()) return out_of_range(position, 0);
        position_ = position;
        return {};
    }

    Result<std::uint8_t> u8() { return read<std::uint8_t>(); }
    Result<std::uint16_t> u16() { return read<std::uint16_t>(); }
    Result<std::uint32_t> u32() { return read<std::uint32_t>(); }
    Result<std::uint64_t> u64() { return read<std::uint64_t>(); }

    Result<std::uint64_t> uleb128() {
        std::uint64_t value = 0;
        for (unsigned shift = 0;; shift += 7) {
            if (shift >= 64) return fail(where() + ": ULEB128 longer than 64 bits");
            Result<std::uint8_t> byte = u8();
            if (!byte) return std::unexpected(byte.error());
            value |= static_cast<std::uint64_t>(*byte & 0x7f) << shift;
            if ((*byte & 0x80) == 0) return value;
        }
    }

    Result<std::int64_t> sleb128() {
        std::int64_t value = 0;
        unsigned shift = 0;
        std::uint8_t byte = 0;
        do {
            if (shift >= 64) return fail(where() + ": SLEB128 longer than 64 bits");
            Result<std::uint8_t> next = u8();
            if (!next) return std::unexpected(next.error());
            byte = *next;
            value |= static_cast<std::int64_t>(static_cast<std::uint64_t>(byte & 0x7f) << shift);
            shift += 7;
        } while ((byte & 0x80) != 0);
        if (shift < 64 && (byte & 0x40) != 0) {
            value |= static_cast<std::int64_t>(~std::uint64_t{0} << shift);
        }
        return value;
    }

    // A NUL-terminated string starting at the current position.
    Result<std::string_view> cstring() {
        const std::size_t start = position_;
        while (position_ < bytes_.size()) {
            if (bytes_[position_] == std::byte{0}) {
                const auto* chars = reinterpret_cast<const char*>(bytes_.data() + start);
                std::string_view text(chars, position_ - start);
                ++position_;
                return text;
            }
            ++position_;
        }
        position_ = start;
        return fail(where() + ": unterminated string");
    }

    std::string where() const { return what_ + " +" + std::to_string(position_); }

private:
    template <typename T>
    Result<T> read() {
        if (position_ > bytes_.size() || bytes_.size() - position_ < sizeof(T)) {
            return out_of_range(position_, sizeof(T));
        }
        T value;
        std::memcpy(&value, bytes_.data() + position_, sizeof(T));
        position_ += sizeof(T);
        return value;
    }

    std::unexpected<Error> out_of_range(std::size_t at, std::size_t length) const {
        return fail(what_ + ": read of " + std::to_string(length) + " bytes at " + std::to_string(at) + " past end (" +
                    std::to_string(bytes_.size()) + ")");
    }

    std::span<const std::byte> bytes_;
    std::string what_;
    std::size_t position_ = 0;
};

}  // namespace nightcap::macho::detail
