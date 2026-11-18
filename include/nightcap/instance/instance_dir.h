// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <utility>

#include "nightcap/base/result.h"

namespace nightcap::instance {

inline constexpr char kInstanceDirVariable[] = "NIGHTCAP_INSTANCE_DIR";

class InstanceDir {
 public:
  static Result<InstanceDir> for_this_install();
  static Result<InstanceDir> at(std::filesystem::path folder);
  static std::optional<InstanceDir> from_environment();

  const std::filesystem::path& path() const { return path_; }
  std::filesystem::path lock_path() const { return path_ / "instance.lock"; }
  std::filesystem::path channel_path() const { return path_ / "channel.sock"; }

 private:
  explicit InstanceDir(std::filesystem::path path) : path_(std::move(path)) {}

  std::filesystem::path path_;
};

}
