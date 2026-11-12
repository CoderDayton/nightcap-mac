// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_UPDATE_READINESS_CANARY_H_
#define NIGHTCAP_UPDATE_READINESS_CANARY_H_

#include <spawn.h>

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace nightcap::update {

// Optional per-request replacement for the POSIX spawn operation.
// It follows posix_spawn return/ownership semantics; empty uses posix_spawn.
using CanarySpawn =
    std::function<int(pid_t*, const char*, const posix_spawn_file_actions_t*,
                      const posix_spawnattr_t*, char* const[], char* const[])>;

// A test launch: throwaway data roots, exit 5 s after the first frame.
struct CanaryOptions {
  std::filesystem::path runtime_binary;
  std::filesystem::path payload_directory;
  std::filesystem::path system_root;
  std::filesystem::path cache_root;
  std::filesystem::path state_root;
  int timeout_seconds = 150;
  CanarySpawn spawn;
};

struct CanaryResult {
  std::filesystem::path log_path;
  int exit_code = -1;
  // Direct posix_spawn return code; zero when spawn was not attempted.
  int spawn_error = 0;
  bool teardown_crash = false;
  std::string error;

  explicit operator bool() const {
    return error.empty() && !log_path.empty() &&
           (exit_code == 0 || teardown_crash);
  }
};

CanaryResult RunReadinessCanary(const CanaryOptions& options);

// Passes when every client patch applied and real frames were presented.
bool ValidateReadinessLog(std::string_view log, std::string* error);

// The same evidence for a launch that crashed after the automatic exit.
bool ValidateTeardownCrashLog(std::string_view log, std::string* error);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_READINESS_CANARY_H_
