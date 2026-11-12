// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/update/unsafe_latest_runner.h"

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "nightcap/update/payload_integrity.h"

extern char** environ;

namespace nightcap::update {
namespace {

// A test launch's private lock and automatic exit are not for a real session.
bool IsOverridden(std::string_view entry) {
  return entry.starts_with("NIGHTCAP_ISOLATED_CANARY=") ||
         entry.starts_with("NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS=");
}

bool IsRegularFile(const std::filesystem::path& path) {
  std::error_code error;
  const std::filesystem::file_status status =
      std::filesystem::symlink_status(path, error);
  return !error && std::filesystem::is_regular_file(status) &&
         !std::filesystem::is_symlink(status);
}

bool IsExecutableRegularFile(const std::filesystem::path& path) {
  return IsRegularFile(path) && access(path.c_str(), X_OK) == 0;
}

std::vector<std::string> CurrentEnvironment() {
  std::vector<std::string> result;
  for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
    result.emplace_back(*entry);
  }
  return result;
}

std::vector<std::string> BuildEnvironment(
    const UnsafeLatestRunOptions& options) {
  const std::vector<std::string> inherited =
      options.inherited_environment.empty() ? CurrentEnvironment()
                                            : options.inherited_environment;
  std::vector<std::string> result;
  result.reserve(inherited.size());
  for (const std::string& entry : inherited) {
    if (entry.find('\0') == std::string::npos && !IsOverridden(entry)) {
      result.push_back(entry);
    }
  }
  return result;
}

}  // namespace

UnsafeLatestRunResult RunUnsafeLatestCandidate(
    const UnsafeLatestRunOptions& options) {
  UnsafeLatestRunResult result;
  if (!IsExecutableRegularFile(options.runtime_binary)) {
    result.error = "unsafe latest runtime is not an executable regular file";
    return result;
  }
  if (!IsRegularFile(options.payload_directory / kPayloadExecutable)) {
    result.error = "unsafe latest payload executable is not a regular file";
    return result;
  }

  std::vector<std::string> environment = BuildEnvironment(options);
  std::vector<char*> environment_pointers;
  environment_pointers.reserve(environment.size() + 1U);
  for (std::string& entry : environment)
    environment_pointers.push_back(entry.data());
  environment_pointers.push_back(nullptr);

  std::string binary = options.runtime_binary.string();
  std::string system_root = options.system_root.string();
  std::string executable =
      (options.payload_directory / kPayloadExecutable).string();
  char unbound_calls_return_zero[] = "--continue";
  char system_root_flag[] = "--system-root";
  char* arguments[] = {binary.data(),     unbound_calls_return_zero,
                       system_root_flag,  system_root.data(),
                       executable.data(), nullptr};
  pid_t child = -1;
  const int spawn_status =
      posix_spawn(&child, options.runtime_binary.c_str(), nullptr, nullptr,
                  arguments, environment_pointers.data());
  if (spawn_status != 0) {
    result.error = "cannot start unsafe latest Roblox: " +
                   std::string(std::strerror(spawn_status));
    return result;
  }

  int status = 0;
  while (waitpid(child, &status, 0) < 0) {
    if (errno == EINTR) continue;
    result.error = "cannot wait for unsafe latest Roblox: " +
                   std::string(std::strerror(errno));
    return result;
  }
  if (!WIFEXITED(status)) {
    result.exit_code = 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
    result.error = "unsafe latest Roblox terminated before a normal exit";
    return result;
  }
  result.exit_code = WEXITSTATUS(status);
  if (result.exit_code != 0) {
    result.error = "unsafe latest Roblox exited with status " +
                   std::to_string(result.exit_code);
  }
  return result;
}

}  // namespace nightcap::update
