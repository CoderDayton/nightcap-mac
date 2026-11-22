// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "patches.h"

namespace nightcap::run {

struct Patch {
  const char* executable;
  const char* name;
  std::span<const std::int16_t> pattern;
  const void* hook;
  bool (*prepare)(unsigned char* function);
};

const Patch& inert_crash_reporter();
const Patch& no_client_self_update();

std::span<unsigned char> text_section(std::uintptr_t header_address, const char* name = "__text");
std::array<unsigned char, 12> jump_to(const void* hook);
bool write_code(void* target, std::span<const unsigned char> bytes);
bool matches(std::span<const std::int16_t> pattern, const unsigned char* code);
std::string_view guest_string(std::uintptr_t string);
const unsigned char* unique_string(std::span<unsigned char> strings, std::string_view text);

}
