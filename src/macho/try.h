// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <expected>
#include <utility>

// NIGHTCAP_TRY declares `var` from a successful Result; both macros return
// the error unchanged on failure.
#define NIGHTCAP_TRY(var, expr)                                    \
  auto var##_result = (expr);                                      \
  if (!var##_result) return std::unexpected(var##_result.error()); \
  auto var = std::move(*var##_result)

#define NIGHTCAP_TRY_VOID(expr)                                        \
  do {                                                                 \
    auto nightcap_try_result = (expr);                                 \
    if (!nightcap_try_result) return std::unexpected(nightcap_try_result.error()); \
  } while (false)
