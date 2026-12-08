// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_UPDATE_CONFIG_H_
#define NIGHTCAP_UPDATE_UPDATE_CONFIG_H_

#include <filesystem>
#include <string>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::update {

struct UpdateConfig {
    bool automatic = true;
    // The launcher installs Nightcap updates without a click; read by the launcher only.
    bool nightcap_automatic = true;
    bool file_loaded = false;
    std::vector<std::string> warnings;
};

Result<UpdateConfig> LoadUpdateConfig(const std::filesystem::path& path);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_UPDATE_CONFIG_H_
