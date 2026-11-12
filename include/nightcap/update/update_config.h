// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_UPDATE_UPDATE_CONFIG_H_
#define NIGHTCAP_UPDATE_UPDATE_CONFIG_H_

#include <filesystem>
#include <string>
#include <vector>

namespace nightcap::update {

struct UpdateConfig {
  bool automatic = true;
  bool launch_after_update = false;
  // 1.0 has one source, Roblox's own download. The key is read so a 0.x
  // file loads; its value picks nothing.
  std::string source = "roblox";
};

struct UpdateConfigResult {
  UpdateConfig config;
  bool file_loaded = false;
  std::vector<std::string> warnings;
  std::string error;

  explicit operator bool() const { return error.empty(); }
};

// Other top-level sections are handled by src/config.
UpdateConfigResult LoadUpdateConfig(const std::filesystem::path& path);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_UPDATE_CONFIG_H_
