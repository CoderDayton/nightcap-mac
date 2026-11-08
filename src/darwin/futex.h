// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <ctime>

namespace nightcap::darwin {

// Returns 0 when woken (or spuriously) and the host errno otherwise:
// EAGAIN when *word != expected, ETIMEDOUT, EINTR.
inline int futex_wait(std::atomic<std::uint32_t>* word, std::uint32_t expected,
                      const timespec* relative = nullptr) {
  const long r = syscall(SYS_futex, word, FUTEX_WAIT | FUTEX_PRIVATE_FLAG, expected, relative, nullptr, 0);
  return r == 0 ? 0 : errno;
}

inline int futex_wait_until_realtime(std::atomic<std::uint32_t>* word, std::uint32_t expected,
                                     const timespec* deadline) {
  const long r = syscall(SYS_futex, word, FUTEX_WAIT_BITSET | FUTEX_PRIVATE_FLAG | FUTEX_CLOCK_REALTIME,
                         expected, deadline, nullptr, FUTEX_BITSET_MATCH_ANY);
  return r == 0 ? 0 : errno;
}

inline void futex_wake(std::atomic<std::uint32_t>* word, int count) {
  syscall(SYS_futex, word, FUTEX_WAKE | FUTEX_PRIVATE_FLAG, count, nullptr, nullptr, 0);
}

inline void futex_wake_all(std::atomic<std::uint32_t>* word) { futex_wake(word, INT_MAX); }

}
