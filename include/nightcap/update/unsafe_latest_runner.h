// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_UPDATE_UNSAFE_LATEST_RUNNER_H_
#define NIGHTCAP_UPDATE_UNSAFE_LATEST_RUNNER_H_

#include <filesystem>
#include <string>
#include <vector>

namespace nightcap::update {

// Launches a downloaded latest payload once without promoting it to the active
// store; no approval is created or modified.
struct UnsafeLatestRunOptions {
  std::filesystem::path runtime_binary;
  std::filesystem::path payload_directory;
  std::filesystem::path system_root;

  // Tests may supply a deterministic environment. Production callers leave
  // this empty to inherit the updater process environment.
  std::vector<std::string> inherited_environment;
};

struct UnsafeLatestRunResult {
  int exit_code = -1;
  std::string error;

  explicit operator bool() const { return error.empty() && exit_code == 0; }
};

UnsafeLatestRunResult RunUnsafeLatestCandidate(
    const UnsafeLatestRunOptions& options);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_UNSAFE_LATEST_RUNNER_H_
