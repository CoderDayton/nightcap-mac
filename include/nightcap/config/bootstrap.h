// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_CONFIG_BOOTSTRAP_H_
#define NIGHTCAP_CONFIG_BOOTSTRAP_H_

#include <filesystem>
#include <string>
#include <string_view>

namespace nightcap::config {

struct BootstrapResult {
  bool created = false;
  bool imported = false;
  std::string error;
  // Something that went wrong after the file was in place.
  std::string warning;

  explicit operator bool() const { return error.empty(); }
};

std::string_view DefaultConfigYaml();

// Publishes the first-run file atomically with mode 0600. An existing regular
// file is kept byte for byte; a symlink or other entry is refused untouched.
// A 0.x config is copied in, never moved: 0.x installs keep reading it.
BootstrapResult EnsureConfigFile(const std::filesystem::path& config_file, const std::filesystem::path& from_0x = {});

}  // namespace nightcap::config

#endif  // NIGHTCAP_CONFIG_BOOTSTRAP_H_
