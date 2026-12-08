// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdarg>
#include <optional>
#include <string_view>

#include "fnd.h"

namespace nightcap::darwin::fnd {

struct StringState {
    std::u16string text;
    std::string utf8;
    bool utf8_valid = false;
};

// The compiler's @"..." literal: flags 0x7c8 for bytes, bit 0x10 set for UTF-16.
struct ConstantLayout {
    Class isa;
    std::uint32_t flags;
    std::uint32_t padding;
    const char* data;
    std::int64_t length;
};

constexpr std::size_t kTaggedStringTag = 2;
constexpr std::size_t kInternedTaggedLimit = std::size_t{1} << 16;

std::optional<Id> tagged_string(std::u16string_view text);
bool is_tagged_string(Id object);
std::u16string tagged_text(Id string);
std::u16string to16(std::string_view text);
std::string to8(std::u16string_view text);
bool is_string(Id object);
StringState* text_state(Id string);
const char* utf8_pointer(Id string);
std::string format_utf8(const std::string& format, std::va_list args);

void define_string_methods();
void define_charset();

}
