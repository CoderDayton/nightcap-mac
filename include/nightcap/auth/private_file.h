// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::auth {

enum class ReadOutcome { kFound, kMissing };

struct PrivateRead {
    ReadOutcome outcome;
    std::string bytes;
};

inline constexpr std::size_t kPrivateFileLimit = 1 << 20;

Result<PrivateRead> read_private_file(const std::filesystem::path& path);
Result<void> write_private_file(const std::filesystem::path& path, std::string_view bytes);
Result<bool> remove_private_file_if(const std::filesystem::path& path, std::string_view expected);

}
