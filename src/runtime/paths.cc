// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/paths.h"

#include <string_view>

namespace nightcap::runtime {
namespace {

// An XDG variable counts only when absolute, as the XDG spec says.
std::filesystem::path XdgHome(const Environment& environment, std::string_view variable,
                              const std::filesystem::path& fallback) {
  const std::filesystem::path configured = environment.GetOr(variable, "");
  return configured.is_absolute() ? configured : fallback;
}

std::filesystem::path Override(const Environment& environment, std::string_view variable,
                               const std::filesystem::path& fallback) {
  return environment.HasNonEmpty(variable) ? std::filesystem::path(environment.GetOr(variable, "")) : fallback;
}

}  // namespace

Paths Paths::FromEnvironment(const Environment& environment) {
  Paths paths;
  paths.home_ = environment.GetOr("HOME", "/root");
  const std::filesystem::path& home = paths.home_;
  const std::filesystem::path config_home = XdgHome(environment, "XDG_CONFIG_HOME", home / ".config");
  paths.config_root_ = Override(environment, "NIGHTCAP_CONFIG_ROOT", config_home / "nightcap");
  paths.config_file_0x_ = config_home / "mocktail/config.yaml";
  paths.data_root_ = Override(environment, "NIGHTCAP_DATA_ROOT",
                              XdgHome(environment, "XDG_DATA_HOME", home / ".local/share") / "nightcap");
  paths.cache_root_ =
      Override(environment, "NIGHTCAP_CACHE_ROOT", XdgHome(environment, "XDG_CACHE_HOME", home / ".cache") / "nightcap");
  paths.state_root_ = Override(environment, "NIGHTCAP_STATE_ROOT",
                               XdgHome(environment, "XDG_STATE_HOME", home / ".local/state") / "nightcap");
  paths.asset_overlay_dir_ = Override(environment, "NIGHTCAP_ASSET_OVERLAY_DIR", paths.data_root_ / "asset_overlay");
  paths.texture_override_dir_ =
      Override(environment, "NIGHTCAP_TEXTURE_OVERRIDE_DIR", paths.config_root_ / "textures");
  return paths;
}

bool Paths::EnsureDirectory(const std::filesystem::path& path, std::error_code* error) {
  std::error_code local_error;
  if (path.empty()) {
    local_error = std::make_error_code(std::errc::invalid_argument);
  } else if (!std::filesystem::create_directories(path, local_error) && !local_error) {
    if (!std::filesystem::is_directory(path, local_error) && !local_error) {
      local_error = std::make_error_code(std::errc::not_a_directory);
    }
  }
  if (error != nullptr) *error = local_error;
  return !local_error;
}

}  // namespace nightcap::runtime
