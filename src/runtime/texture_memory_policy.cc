// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/texture_memory_policy.h"

#include <algorithm>

#include "host_hardware.h"

namespace nightcap::runtime {
namespace {

constexpr std::uint64_t kMebibyte = 1024U * 1024U;
constexpr std::uint64_t kMinimumHostMemoryBytes = 2048U * kMebibyte;
constexpr std::uint64_t kMinimumBudgetBytes = 256U * kMebibyte;
constexpr std::uint64_t kMaximumBudgetBytes = 1536U * kMebibyte;

}

std::uint64_t DetectHostMemoryBytes() { return TotalMemoryBytes(); }

std::uint64_t CalculateTextureMemoryBudgetBytes(std::uint64_t host_memory_bytes) {
  if (host_memory_bytes < kMinimumHostMemoryBytes) return 0;
  return std::clamp(host_memory_bytes / 8U, kMinimumBudgetBytes, kMaximumBudgetBytes);
}

}
