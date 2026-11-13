// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_TEXTURE_MEMORY_POLICY_H_
#define NIGHTCAP_RUNTIME_TEXTURE_MEMORY_POLICY_H_

#include <cstdint>

namespace nightcap::runtime {

std::uint64_t DetectHostMemoryBytes();
std::uint64_t CalculateTextureMemoryBudgetBytes(std::uint64_t host_memory_bytes);

}

#endif
