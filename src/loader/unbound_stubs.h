// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::loader::detail {

// Executable stubs standing in for imports nothing defines. Calling one
// prints its message to stderr and aborts, so a missing function shows up
// by name instead of as a jump to address 0.
class UnboundStubs {
 public:
  UnboundStubs() = default;
  UnboundStubs(const UnboundStubs&) = delete;
  UnboundStubs& operator=(const UnboundStubs&) = delete;
  ~UnboundStubs();

  Result<std::uintptr_t> create(std::string message);

  // Makes every stub executable and read-only. Call once binding is done.
  Result<void> seal();

 private:
  struct Block {
    std::byte* data = nullptr;
    std::size_t used = 0;
  };

  std::vector<Block> blocks_;
  std::deque<std::string> messages_;
  bool sealed_ = false;
};

}  // namespace nightcap::loader::detail
