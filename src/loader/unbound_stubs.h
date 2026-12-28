// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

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
// by name instead of as a jump to address 0. With set_continue_after_call the
// first call of each logs and every call returns 0 instead.
class UnboundStubs {
public:
    UnboundStubs() = default;
    UnboundStubs(const UnboundStubs&) = delete;
    UnboundStubs& operator=(const UnboundStubs&) = delete;
    ~UnboundStubs();

    Result<std::uintptr_t> create(std::string message);

    // Process-wide.
    static void set_continue_after_call(bool enable);

    // Makes the stubs created since the last seal executable and read-only. Call after each binding.
    Result<void> seal();

private:
    struct Block {
        std::byte* data = nullptr;
        std::size_t used = 0;
    };

    std::vector<Block> blocks_;
    std::deque<std::string> messages_;
    std::size_t sealed_blocks_ = 0;
};

}  // namespace nightcap::loader::detail
