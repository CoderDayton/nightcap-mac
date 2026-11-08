// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <bit>
#include <cerrno>
#include <type_traits>

#include "../errno.h"
#include "../registry.h"

namespace nightcap::darwin::generated {

// Converts a host result to the forwarder's return type. C++ overloads some
// C functions (strchr returns const char* for a const argument), so a pointer
// may differ from the C declaration in constness.
template <typename R, typename T>
R forward(T value) {
  if constexpr (std::is_pointer_v<R> && std::is_pointer_v<T>) {
    return std::bit_cast<R>(value);
  } else {
    return static_cast<R>(value);
  }
}

void register_functions(loader::HostLibrary& library);

}
