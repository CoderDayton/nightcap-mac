// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

namespace nightcap::runtime {

// An x86_64 Mach-O MH_EXECUTE file, thin or universal. Reads only its headers.
bool IsMachOProgram(const std::filesystem::path& file);
// Gives each Mach-O program directly in `directory` execute bits, as macOS installs them.
void MarkMachOPrograms(const std::filesystem::path& directory);

}
