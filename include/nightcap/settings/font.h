// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "nightcap/base/result.h"

namespace nightcap::settings {

struct InstalledFont {
    std::filesystem::path file;
    std::string family;
};

Result<std::string> FontFamily(const std::filesystem::path& file);
std::optional<InstalledFont> CurrentFont(const std::filesystem::path& font_dir);
Result<InstalledFont> InstallFont(const std::filesystem::path& file, const std::filesystem::path& font_dir);
Result<void> RemoveFont(const std::filesystem::path& font_dir);

}
