// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstdint>
#include <string_view>

namespace nightcap::run {

// Patches the loaded main executable, named by its file name; `slide` is its
// load slide.
void apply_client_patches(std::string_view executable, std::intptr_t slide);

}  // namespace nightcap::run
