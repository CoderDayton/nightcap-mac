// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "../support/scratch.h"

namespace nightcap::auth::testing {

using TempDir = test_support::ScratchDir;

inline std::string slurp(const std::filesystem::path& path) { return test_support::ReadFile(path); }

inline void put(const std::filesystem::path& path, std::string_view bytes, std::filesystem::perms mode) {
    test_support::WriteFile(path, bytes);
    std::filesystem::permissions(path, mode);
}

}
