// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_CONFIG_LOAD_H_
#define NIGHTCAP_CONFIG_LOAD_H_

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/config/settings.h"
#include "nightcap/runtime/environment.h"

namespace nightcap::config {

struct IgnoredKey {
  std::string key;
  std::string reason;
  // The key itself is unknown, rather than its value.
  bool unknown_key = false;
  std::string value;
};

struct LoadResult {
  Settings settings;
  bool file_loaded = false;
  std::string error;
  std::vector<IgnoredKey> ignored;

  explicit operator bool() const { return error.empty(); }
};

// An environment variable named for a key wins over the file, and an invalid
// one fails the load. A bad value in the file is only left out. A version
// other than 1, or a broken rule between keys, fails.
LoadResult Load(const runtime::Environment& environment, const std::filesystem::path& config_file);
LoadResult LoadText(const runtime::Environment& environment, std::string_view text);

bool ExportEnvironment(const Settings& settings, std::string* error = nullptr);

}  // namespace nightcap::config

#endif  // NIGHTCAP_CONFIG_LOAD_H_
