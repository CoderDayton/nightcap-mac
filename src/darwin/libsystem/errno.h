// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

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

// Sets Darwin's errno and returns -1, for a call refused before reaching the host.
inline int darwin_error(int darwin) {
    *darwin_errno_location() = darwin;
    return -1;
}

// Runs f, a host call, and copies its errno into Darwin's when failed(result).
// A call that succeeds leaves Darwin's errno alone, even if glibc changed its own.
template <typename F, typename Failed>
auto host_call(F f, Failed failed) {
    errno = 0;
    auto result = f();
    if (failed(result)) store_host_errno();
    return result;
}

// For calls that fail with a null pointer or a negative number.
template <typename F>
auto host_call(F f) {
    return host_call(f, [](const auto& result) {
        using R = std::decay_t<decltype(result)>;
        if constexpr (std::is_pointer_v<R>) {
            return result == nullptr;
        } else {
            static_assert(std::is_signed_v<R>, "an unsigned result needs its own failure test");
            return result < 0;
        }
    });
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
