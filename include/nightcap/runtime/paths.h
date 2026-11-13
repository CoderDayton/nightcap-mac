// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_PATHS_H_
#define NIGHTCAP_RUNTIME_PATHS_H_

#include <filesystem>
#include <system_error>

#include "nightcap/runtime/environment.h"

namespace nightcap::runtime {

// Where Nightcap keeps its files: a "nightcap" folder under each XDG root, or
// the NIGHTCAP_*_ROOT override.
class Paths {
 public:
  static Paths FromEnvironment(const Environment& environment);

  const std::filesystem::path& home() const { return home_; }
  const std::filesystem::path& config_root() const { return config_root_; }
  const std::filesystem::path& data_root() const { return data_root_; }
  const std::filesystem::path& cache_root() const { return cache_root_; }
  const std::filesystem::path& state_root() const { return state_root_; }

  std::filesystem::path config_file() const { return config_root_ / "config.yaml"; }
  // Nightcap 0.x's config, copied into config_file() on the first 1.0 start.
  const std::filesystem::path& config_file_0x() const { return config_file_0x_; }
  std::filesystem::path cookie_file() const { return data_root_ / "auth" / "roblox.cookie"; }
  std::filesystem::path cookie_jar_file() const { return data_root_ / "auth" / "roblox.cookies.json"; }
  std::filesystem::path logs_root() const { return state_root_ / "logs"; }
  std::filesystem::path downloads_root() const { return cache_root_ / "downloads"; }
  const std::filesystem::path& asset_overlay_dir() const { return asset_overlay_dir_; }
  const std::filesystem::path& texture_override_dir() const { return texture_override_dir_; }
  std::filesystem::path sky_library_dir() const { return data_root_ / "skies"; }
  // The font picked in Settings, the only file in the folder.
  std::filesystem::path custom_font_dir() const { return data_root_ / "custom_font"; }
  std::filesystem::path custom_font_overlay_dir() const { return data_root_ / "custom_font_overlay"; }

  static bool EnsureDirectory(const std::filesystem::path& path, std::error_code* error = nullptr);

 private:
  std::filesystem::path home_ = "/root";
  std::filesystem::path config_root_;
  std::filesystem::path config_file_0x_;
  std::filesystem::path data_root_;
  std::filesystem::path cache_root_;
  std::filesystem::path state_root_;
  std::filesystem::path asset_overlay_dir_;
  std::filesystem::path texture_override_dir_;
};

}  // namespace nightcap::runtime

#endif  // NIGHTCAP_RUNTIME_PATHS_H_
