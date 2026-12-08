// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_AIR_METALLIB_H_
#define NIGHTCAP_AIR_METALLIB_H_

#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::air {

enum class Stage { kVertex, kFragment, kKernel };

struct LibraryFunction {
    std::string name;
    Stage stage = Stage::kVertex;
    // LLVM bitcode with its wrapper header, inside the data that was read.
    std::span<const std::byte> bitcode;
};

// The functions of a `MTLB` file, what `newLibraryWithData:` is handed.
// Fails for anything truncated or pointing outside `data`.
Result<std::vector<LibraryFunction>> ReadMetallib(std::span<const std::byte> data);

}

#endif
