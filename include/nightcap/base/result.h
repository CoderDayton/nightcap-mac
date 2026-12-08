// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <expected>
#include <string>
#include <utility>

namespace nightcap {

// Messages name the structure and offset that failed, so a log line is
// enough to find the problem in a hex dump.
struct Error {
    std::string message;
};

template <typename T>
using Result = std::expected<T, Error>;

inline std::unexpected<Error> fail(std::string message) { return std::unexpected<Error>(Error{std::move(message)}); }

}  // namespace nightcap

// NIGHTCAP_TRY declares `var` from a successful Result; both macros return
// the error unchanged on failure.
#define NIGHTCAP_TRY(var, expr)                                      \
    auto var##_result = (expr);                                      \
    if (!var##_result) return std::unexpected(var##_result.error()); \
    auto var = std::move(*var##_result)

#define NIGHTCAP_TRY_VOID(expr)                                                        \
    do {                                                                               \
        auto nightcap_try_result = (expr);                                             \
        if (!nightcap_try_result) return std::unexpected(nightcap_try_result.error()); \
    } while (false)

// The _IN forms prefix the error with "<context>: ", such as a file path.
#define NIGHTCAP_TRY_IN(var, expr, context)                                                      \
    auto var##_result = (expr);                                                                  \
    if (!var##_result) return ::nightcap::fail((context) + ": " + var##_result.error().message); \
    auto var = std::move(*var##_result)

#define NIGHTCAP_TRY_VOID_IN(expr, context)                                                  \
    do {                                                                                     \
        auto nightcap_try_result = (expr);                                                   \
        if (!nightcap_try_result) {                                                          \
            return ::nightcap::fail((context) + ": " + nightcap_try_result.error().message); \
        }                                                                                    \
    } while (false)
