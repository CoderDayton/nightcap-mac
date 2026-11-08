// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <gtest/gtest.h>

#include <cstddef>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/macho/image.h"

namespace nightcap::macho::testing {

// Loads a fixture built by tests/CMakeLists.txt. Tests call
// NIGHTCAP_REQUIRE_FIXTURES() first so they skip when clang/ld64.lld were
// not found at configure time.
inline std::vector<std::byte> read_fixture(std::string_view name) {
#ifdef NIGHTCAP_MACHO_FIXTURE_DIR
  std::ifstream in(std::string(NIGHTCAP_MACHO_FIXTURE_DIR) + "/" + std::string(name),
                   std::ios::binary);
  std::vector<char> chars((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  std::vector<std::byte> bytes(chars.size());
  for (std::size_t i = 0; i < chars.size(); ++i) bytes[i] = static_cast<std::byte>(chars[i]);
  return bytes;
#else
  (void)name;
  return {};
#endif
}

inline std::optional<std::uint64_t> symbol_value(const std::vector<Symbol>& symbols,
                                                 std::string_view name) {
  for (const Symbol& symbol : symbols) {
    if (symbol.name == name && !symbol.is_undefined()) return symbol.value;
  }
  return std::nullopt;
}

}  // namespace nightcap::macho::testing

#ifdef NIGHTCAP_MACHO_FIXTURE_DIR
#define NIGHTCAP_REQUIRE_FIXTURES() (void)0
#else
#define NIGHTCAP_REQUIRE_FIXTURES() GTEST_SKIP() << "Mach-O fixtures need clang and ld64.lld"
#endif
