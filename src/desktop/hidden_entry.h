// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::desktop {

// The Desktop Entry spec's Hidden key: desktops treat the entry as deleted.
bool entry_hidden(const std::vector<std::string>& lines);
std::string with_hidden(const std::vector<std::string>& lines, bool hidden);
// A key of the [Desktop Entry] group; empty when missing.
std::string_view entry_value(const std::vector<std::string>& lines, std::string_view key);
// How the first of `entries` that exists starts Nightcap, without the link field it ends in; `program` without one.
Result<std::string> start_command(const std::vector<std::filesystem::path>& entries,
                                  const std::filesystem::path& program);

}
