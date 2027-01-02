// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>

namespace nightcap::instance {

// The file this process runs, or the one an update put in its place. Empty if it can't be read.
std::filesystem::path running_program();
std::filesystem::path install_identity();
std::string install_key();
// A short name for a path, the same every time.
std::string path_key(const std::filesystem::path& path);

}
