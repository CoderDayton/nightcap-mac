// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cerrno>
#include <type_traits>

namespace nightcap::darwin {

int* darwin_errno_location();

// Host errors with no Darwin equivalent become EIO (5).
int to_darwin_errno(int host);
// Returns 0 for Darwin errors with no host equivalent.
int to_host_errno(int darwin);

inline void store_host_errno() {
  if (errno != 0) *darwin_errno_location() = to_darwin_errno(errno);
}

// Copies errno a host call sets into Darwin's errno; success leaves it alone.
template <auto F>
struct ErrnoCall;

template <typename R, typename... A, R (*F)(A...)>
struct ErrnoCall<F> {
  static R call(A... args) {
    errno = 0;
    if constexpr (std::is_void_v<R>) {
      F(args...);
      store_host_errno();
    } else {
      R result = F(args...);
      store_host_errno();
      return result;
    }
  }
};

template <typename R, typename... A, R (*F)(A...) noexcept>
struct ErrnoCall<F> {
  static R call(A... args) {
    errno = 0;
    if constexpr (std::is_void_v<R>) {
      F(args...);
      store_host_errno();
    } else {
      R result = F(args...);
      store_host_errno();
      return result;
    }
  }
};

}
