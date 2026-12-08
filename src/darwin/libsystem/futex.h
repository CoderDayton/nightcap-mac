// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <ctime>

#include "nightcap/graphics/pacing.h"

namespace nightcap::darwin {

// Returns 0 when woken (or spuriously) and the host errno otherwise:
// EAGAIN when *word != expected, ETIMEDOUT, EINTR.
inline int futex_wait(std::atomic<std::uint32_t>* word, std::uint32_t expected, const timespec* relative = nullptr,
                      graphics::pacing::Wait kind = graphics::pacing::Wait::kOther) {
    const std::uint64_t start = graphics::pacing::Now();
    const long r = syscall(SYS_futex, word, FUTEX_WAIT | FUTEX_PRIVATE_FLAG, expected, relative, nullptr, 0);
    const int error = r == 0 ? 0 : errno;
    const std::uint64_t end = graphics::pacing::Now();
    graphics::pacing::Record(kind, start, end);
    if (error == ETIMEDOUT && relative != nullptr)
        graphics::pacing::TimedOut(graphics::pacing::ToNs(*relative), end - start);
    errno = error;
    return error;
}

inline int futex_wait_until_realtime(std::atomic<std::uint32_t>* word, std::uint32_t expected, const timespec* deadline,
                                     graphics::pacing::Wait kind = graphics::pacing::Wait::kOther) {
    timespec real{};
    if (deadline != nullptr) clock_gettime(CLOCK_REALTIME, &real);
    const std::uint64_t start = graphics::pacing::Now();
    const long r = syscall(SYS_futex, word, FUTEX_WAIT_BITSET | FUTEX_PRIVATE_FLAG | FUTEX_CLOCK_REALTIME, expected,
                           deadline, nullptr, FUTEX_BITSET_MATCH_ANY);
    const int error = r == 0 ? 0 : errno;
    const std::uint64_t end = graphics::pacing::Now();
    graphics::pacing::Record(kind, start, end);
    if (error == ETIMEDOUT && deadline != nullptr) {
        const std::uint64_t asked = graphics::pacing::ToNs(*deadline), now = graphics::pacing::ToNs(real);
        graphics::pacing::TimedOut(asked > now ? asked - now : 0, end - start);
    }
    errno = error;
    return error;
}

inline void futex_wake(std::atomic<std::uint32_t>* word, int count) {
    syscall(SYS_futex, word, FUTEX_WAKE | FUTEX_PRIVATE_FLAG, count, nullptr, nullptr, 0);
}

inline void futex_wake_all(std::atomic<std::uint32_t>* word) { futex_wake(word, INT_MAX); }

}
