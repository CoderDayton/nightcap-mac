// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/runtime/environment.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/paths.h"
#include "update/io/file_lock.h"
#include "update/roblox/provider.h"
#include "update/core/run_update.h"

#ifndef NIGHTCAP_DEFAULT_COMPATIBILITY_MANIFEST
#define NIGHTCAP_DEFAULT_COMPATIBILITY_MANIFEST ""
#endif
#ifndef NIGHTCAP_DEFAULT_SYSTEM_ROOT
#define NIGHTCAP_DEFAULT_SYSTEM_ROOT ""
#endif
#ifndef NIGHTCAP_DEFAULT_RUNTIME
#define NIGHTCAP_DEFAULT_RUNTIME ""
#endif

namespace {

using nightcap::update::Path;

constexpr char kUsage[] =
    "usage: nightcap-updater COMMAND [OPTIONS]\n"
    "  update [--startup-preflight] [--no-latest-check] [--skip-canary] [--download-only]\n"
    "  check-latest\n"
    "  verify-current\n"
    "  status\n"
    "  rollback\n"
    "  prepare-client OUTPUT ZIP CLIENT_VERSION\n";

int UsageError(const std::string& what) {
  std::fprintf(stderr, "[native-updater] %s\n%s", what.c_str(), kUsage);
  return 2;
}

int Failure(const std::string& message) {
  std::fprintf(stderr, "[native-updater] %s\n", message.c_str());
  return 1;
}

bool IsRegularFile(const Path& path) {
  std::error_code error;
  return std::filesystem::is_regular_file(path, error);
}

nightcap::update::RobloxEnvironment ResolveEnvironment() {
  const nightcap::runtime::ProcessEnvironment process;
  const nightcap::runtime::Paths paths = nightcap::runtime::Paths::FromEnvironment(process);
  nightcap::update::RobloxEnvironment env;
  env.config_file = paths.config_file();
  env.data_root = paths.data_root();
  env.cache_root = paths.cache_root();
  env.state_root = paths.state_root();

  std::error_code error;
  const Path executable = std::filesystem::read_symlink("/proc/self/exe", error);
  const Path dir = executable.parent_path();
  const std::string leaf = dir.filename().string();
  const std::string parent_leaf = dir.parent_path().filename().string();
  const bool private_dir = leaf == "nightcap" && (parent_leaf == "lib" || parent_leaf == "lib64" || parent_leaf == "libexec");
  const Path prefix = private_dir ? dir.parent_path().parent_path() : dir.parent_path();

  if (const auto set = process.Get("NIGHTCAP_UPDATE_COMPATIBILITY_PATH"); set && !set->empty()) {
    env.catalog_path = *set;
  } else {
    for (const Path& candidate : {prefix / "share" / "nightcap" / "metadata" / "roblox_compatibility.json",
                                  prefix / "metadata" / "roblox_compatibility.json"}) {
      if (IsRegularFile(candidate)) {
        env.catalog_path = candidate;
        break;
      }
    }
    if (env.catalog_path.empty()) env.catalog_path = NIGHTCAP_DEFAULT_COMPATIBILITY_MANIFEST;
  }

  if (const auto set = process.Get("NIGHTCAP_SYSTEM_ROOT"); set && !set->empty()) {
    env.system_root = *set;
  } else if (const Path installed = nightcap::runtime::InstalledSystemRoot(); !installed.empty()) {
    env.system_root = installed;
  } else {
    env.system_root = NIGHTCAP_DEFAULT_SYSTEM_ROOT;
  }

  if (const auto set = process.Get("NIGHTCAP_UPDATE_CANARY_BIN"); set && !set->empty()) {
    env.canary_launcher = *set;
  } else if (private_dir && IsRegularFile(prefix / "bin" / "nightcap")) {
    env.canary_launcher = prefix / "bin" / "nightcap";
  } else if (IsRegularFile(dir / "nightcap")) {
    env.canary_launcher = dir / "nightcap";
  } else {
    env.canary_launcher = NIGHTCAP_DEFAULT_RUNTIME;
  }

  if (const auto set = process.Get("NIGHTCAP_UPDATE_RUNTIME_BINARY"); set && !set->empty()) {
    env.runtime_binary = *set;
  } else {
    env.runtime_binary = env.canary_launcher;
  }
  return env;
}

bool ArmBackgroundMode() {
  (void)setpriority(PRIO_PROCESS, 0, 19);
  const char* parent = std::getenv("NIGHTCAP_UPDATE_PARENT_PID");
  if (parent == nullptr || *parent == '\0') return true;
  char* end = nullptr;
  const long pid = std::strtol(parent, &end, 10);
  if (end == parent || *end != '\0' || pid <= 0) return true;
  (void)prctl(PR_SET_PDEATHSIG, SIGTERM);
  if (kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH) return false;
  return true;
}

int RunUpdateCommand(const std::vector<std::string>& args) {
  nightcap::update::RunOptions options;
  for (const std::string& arg : args) {
    if (arg == "--force-run-latest") {
      std::fputs("[native-updater] --force-run-latest is no longer supported\n", stderr);
      return 2;
    }
    if (arg == "--startup-preflight") {
      options.startup_preflight = true;
    } else if (arg == "--no-latest-check") {
      options.no_latest_check = true;
    } else if (arg == "--skip-canary") {
      options.skip_canary = true;
    } else if (arg == "--download-only") {
      options.download_only = true;
    } else {
      return UsageError("unknown option: " + arg);
    }
  }
  if (options.download_only && !ArmBackgroundMode()) return 0;
  nightcap::update::RobloxEnvironment env = ResolveEnvironment();
  nightcap::update::RunServices services;
  services.progress = nightcap::update::Progress::FromEnvironment();
  services.cache_dir = env.cache_root / "update";
  nightcap::update::RobloxProduct product(std::move(env));
  const nightcap::update::RunOutcome outcome = nightcap::update::RunUpdate(product, options, services);
  if (outcome.exit_code == 0 && !outcome.active_payload_id.empty()) {
    std::printf("%s\n", outcome.active_payload_id.c_str());
  }
  return outcome.exit_code;
}

int Run(int argc, char** argv) {
  if (argc < 2) return UsageError("a command is required");
  const std::string command = argv[1];
  const std::vector<std::string> args(argv + 2, argv + argc);
  if (command == "update") return RunUpdateCommand(args);

  constexpr auto kLockWait = std::chrono::seconds(30);
  if (command == "check-latest" || command == "verify-current" || command == "status" || command == "rollback") {
    if (!args.empty()) return UsageError("unknown option: " + args.front());
    nightcap::update::RobloxProduct product(ResolveEnvironment());
    if (command == "check-latest") {
      auto latest = product.CheckLatest();
      if (!latest) return Failure(latest.error().message);
      std::printf("%s %s\n", latest->version_name.c_str(), latest->client_version.c_str());
      return 0;
    }
    nightcap::update::Store store = product.OpenStore(kLockWait);
    if (command == "verify-current") {
      auto current = product.VerifyCurrent(store);
      if (!current) return Failure(current.error().message);
      std::printf("%s\n", current->payload_id.c_str());
      return 0;
    }
    if (command == "status") {
      auto status = product.Status(store);
      if (!status) return Failure(status.error().message);
      std::fputs(nightcap::update::DumpJson(*status).c_str(), stdout);
      return 0;
    }
    if (auto made = nightcap::update::MakeDirectories(product.StoreRoot(), 0700); !made) {
      return Failure(made.error().message);
    }
    auto lock = nightcap::update::AcquireFileLock(product.StoreRoot() / ".native-update.lock", kLockWait);
    if (!lock) return Failure(lock.error().message);
    auto restored = product.Rollback(store);
    if (!restored) return Failure(restored.error().message);
    std::printf("%s\n", restored->payload_id.c_str());
    return 0;
  }
  if (command == "prepare-client") {
    if (args.size() != 3) return UsageError("prepare-client needs OUTPUT ZIP CLIENT_VERSION");
    nightcap::update::RobloxProduct product(ResolveEnvironment());
    auto prepared = product.PrepareClient(args[0], args[1], args[2]);
    if (!prepared) return Failure(prepared.error().message);
    std::printf("%s\n", prepared->c_str());
    return 0;
  }
  return UsageError("unknown command: " + command);
}

}  // namespace

int main(int argc, char** argv) { return Run(argc, argv); }
