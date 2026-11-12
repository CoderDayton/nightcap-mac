// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_CONFIG_FFLAGS_FILE_H_
#define NIGHTCAP_CONFIG_FFLAGS_FILE_H_

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace nightcap::config {

struct FflagsMergeResult {
  std::string json;
  bool loaded = false;
  std::size_t count = 0;
  std::string error;
};

// Loads a flat, optional fflags JSON file underneath caller-provided values.
// count is the number of file entries added after caller values take
// precedence.
FflagsMergeResult LoadAndMergeFflagsFile(const std::filesystem::path& path,
                                         std::string_view base_json);

}  // namespace nightcap::config

#endif  // NIGHTCAP_CONFIG_FFLAGS_FILE_H_
