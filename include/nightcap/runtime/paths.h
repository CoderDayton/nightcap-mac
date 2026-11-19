// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/runtime/environment.h"

namespace nightcap::runtime {

class Paths {
 public:
  static Paths FromEnvironment(const Environment& environment);

  const std::filesystem::path& home() const { return home_; }
  const std::filesystem::path& config_root() const { return config_root_; }
  const std::filesystem::path& data_root() const { return data_root_; }
  const std::filesystem::path& cache_root() const { return cache_root_; }
  const std::filesystem::path& state_root() const { return state_root_; }
  const std::filesystem::path& asset_overlay_dir() const { return asset_overlay_dir_; }
  const std::filesystem::path& texture_override_dir() const { return texture_override_dir_; }
  const std::filesystem::path& config_file_0x() const { return config_file_0x_; }

  std::filesystem::path config_file() const { return config_root_ / "config.yaml"; }
  std::filesystem::path cookie_file() const { return data_root_ / "auth/roblox.cookie"; }
  std::filesystem::path cookie_jar_file() const { return data_root_ / "auth/roblox.cookies.json"; }
  std::filesystem::path logs_root() const { return state_root_ / "logs"; }
  std::filesystem::path sky_library_dir() const { return data_root_ / "skies"; }
  std::filesystem::path custom_font_dir() const { return data_root_ / "custom_font"; }
  std::filesystem::path custom_font_overlay_dir() const { return data_root_ / "custom_font_overlay"; }

  const std::vector<std::string>& ignored_overrides() const { return ignored_overrides_; }

  static Result<void> EnsureDirectory(const std::filesystem::path& path);

 private:
  std::filesystem::path home_;
  std::filesystem::path config_root_;
  std::filesystem::path data_root_;
  std::filesystem::path cache_root_;
  std::filesystem::path state_root_;
  std::filesystem::path asset_overlay_dir_;
  std::filesystem::path texture_override_dir_;
  std::filesystem::path config_file_0x_;
  std::vector<std::string> ignored_overrides_;
};

}
