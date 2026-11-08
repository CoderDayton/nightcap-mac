// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <expected>
#include <string>
#include <utility>

namespace nightcap::macho {

// A parse failure. Messages name the structure and offset that failed, so a
// log line is enough to find the problem in a hex dump.
struct Error {
  std::string message;
};

template <typename T>
using Result = std::expected<T, Error>;

inline std::unexpected<Error> fail(std::string message) {
  return std::unexpected<Error>(Error{std::move(message)});
}

}  // namespace nightcap::macho
