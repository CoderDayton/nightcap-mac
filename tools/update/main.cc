// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include <unistd.h>

#include <array>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/runtime/environment.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/paths.h"
#include "nightcap/update/background_update_process.h"
#include "nightcap/update/client_bundle.h"
#include "nightcap/update/compatibility_catalog.h"
#include "nightcap/update/payload_store.h"
#include "nightcap/update/roblox_provider.h"
#include "nightcap/update/update_coordinator.h"

#ifndef NIGHTCAP_DEFAULT_COMPATIBILITY_MANIFEST
#define NIGHTCAP_DEFAULT_COMPATIBILITY_MANIFEST \
  "config/roblox_compatibility.json"
#endif

#ifndef NIGHTCAP_DEFAULT_SYSTEM_ROOT
#define NIGHTCAP_DEFAULT_SYSTEM_ROOT "darwin-root"
#endif

#ifndef NIGHTCAP_DEFAULT_RUNTIME
#define NIGHTCAP_DEFAULT_RUNTIME "nightcap-run"
#endif

namespace {

std::optional<std::string> Environment(std::string_view name) {
  const char* value = std::getenv(std::string(name).c_str());
  if (value == nullptr || value[0] == '\0') return std::nullopt;
  return value;
}

std::filesystem::path ExecutablePath() {
  std::array<char, 4097> path{};
  const ssize_t size =
      readlink("/proc/self/exe", path.data(), path.size() - 1U);
  if (size <= 0 || static_cast<std::size_t>(size) >= path.size()) return {};
  path[static_cast<std::size_t>(size)] = '\0';
  return path.data();
}

bool IsPrivateBinaryDirectory(const std::filesystem::path& directory) {
  const auto parent = directory.parent_path();
  return directory.filename() == "nightcap" &&
         (parent.filename() == "lib" || parent.filename() == "lib64" ||
          parent.filename() == "libexec");
}

std::filesystem::path InstalledMetadata(std::string_view name) {
  const std::filesystem::path executable = ExecutablePath();
  if (executable.empty()) return {};
  const std::filesystem::path directory = executable.parent_path();
  const auto parent = directory.parent_path();
  const auto prefix =
      IsPrivateBinaryDirectory(directory) ? parent.parent_path() : parent;
  for (const auto& metadata :
       {prefix / "share/nightcap/metadata", prefix / "metadata"}) {
    const auto candidate = metadata / name;
    std::error_code error;
    if (std::filesystem::is_regular_file(candidate, error)) return candidate;
  }
  return {};
}

std::filesystem::path DefaultRuntime() {
  const std::filesystem::path directory = ExecutablePath().parent_path();
  std::error_code error;
  if (IsPrivateBinaryDirectory(directory)) {
    const std::filesystem::path public_runtime =
        directory.parent_path().parent_path() / "bin/nightcap-run";
    if (std::filesystem::is_regular_file(public_runtime, error)) {
      return public_runtime;
    }
  }
  const std::filesystem::path sibling = directory / "nightcap-run";
  if (std::filesystem::is_regular_file(sibling, error)) return sibling;
  return NIGHTCAP_DEFAULT_RUNTIME;
}

nightcap::update::UpdatePaths ResolvePaths() {
  const nightcap::runtime::ProcessEnvironment environment;
  const auto roots = nightcap::runtime::Paths::FromEnvironment(environment);
  nightcap::update::UpdatePaths paths;
  paths.config_file = roots.config_file();
  paths.data_root = roots.data_root();
  paths.cache_root = roots.cache_root();
  paths.state_root = roots.state_root();
  const std::filesystem::path installed_compatibility =
      InstalledMetadata("roblox_compatibility.json");
  paths.compatibility_manifest =
      Environment("NIGHTCAP_UPDATE_COMPATIBILITY_PATH")
          .value_or(installed_compatibility.empty()
                        ? NIGHTCAP_DEFAULT_COMPATIBILITY_MANIFEST
                        : installed_compatibility.string());
  if (const auto root = Environment("NIGHTCAP_SYSTEM_ROOT")) {
    paths.system_root = *root;
  } else {
    const std::filesystem::path installed_root = nightcap::runtime::InstalledSystemRoot();
    paths.system_root = installed_root.empty() ? std::filesystem::path(NIGHTCAP_DEFAULT_SYSTEM_ROOT)
                                               : installed_root;
  }
  paths.runtime_launcher = Environment("NIGHTCAP_UPDATE_CANARY_BIN")
                               .value_or(DefaultRuntime().string());
  paths.runtime_binary = Environment("NIGHTCAP_UPDATE_RUNTIME_BINARY")
                             .value_or(paths.runtime_launcher.string());
  return paths;
}

int ProgressDescriptor() {
  const auto value = Environment("NIGHTCAP_UPDATE_PROGRESS_FD");
  if (!value.has_value()) return -1;
  int descriptor = -1;
  const auto parsed =
      std::from_chars(value->data(), value->data() + value->size(), descriptor);
  return parsed.ec == std::errc() &&
                 parsed.ptr == value->data() + value->size() && descriptor >= 0
             ? descriptor
             : -1;
}

void Usage(std::ostream& output) {
  output << "Usage: nightcap-updater COMMAND [OPTIONS]\n\n"
            "Commands:\n"
            "  update [--startup-preflight] [--no-latest-check] "
            "[--skip-canary] [--download-only] [--force-run-latest]\n"
            "  check-latest\n"
            "  verify-current\n"
            "  prepare-client OUTPUT ZIP CLIENT_VERSION\n"
            "  status\n"
            "  rollback\n";
}

int Fail(std::string_view error) {
  std::cerr << "[native-updater] " << error << '\n';
  return 1;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    Usage(std::cerr);
    return 2;
  }
  const nightcap::update::UpdatePaths paths = ResolvePaths();
  const std::string_view command = argv[1];
  nightcap::update::PayloadStore store(
      paths.data_root, paths.compatibility_manifest, paths.runtime_binary);
  if (command == "check-latest") {
    if (argc != 2) return 2;
    const nightcap::update::ProviderVersion latest =
        nightcap::update::RobloxProvider().CheckLatest();
    if (!latest) return Fail(latest.error);
    std::cout << latest.version_name << ' ' << latest.client_version << '\n';
    return 0;
  }
  if (command == "status") {
    if (argc != 2) return 2;
    std::string error;
    const std::string status = store.StatusJson(&error);
    if (!error.empty()) return Fail(error);
    std::cout << status;
    return 0;
  }
  if (command == "verify-current") {
    if (argc != 2) return 2;
    const auto current = store.VerifyCurrent();
    if (!current) return Fail(current.error);
    std::cout << current.payload_id << '\n';
    return 0;
  }
  if (command == "prepare-client") {
    if (argc != 5) return 2;
    const auto catalog = nightcap::update::LoadCompatibilityCatalog(
        paths.compatibility_manifest);
    if (!catalog) return Fail(catalog.error);
    const std::string_view client_version = argv[4];
    for (const auto& profile : catalog.profiles) {
      if (profile.client_version != client_version) continue;
      const auto prepared = nightcap::update::PreparePayloadFromArchive(
          argv[3], nightcap::update::ExactPayloadIdentity(profile), argv[2],
          "native-local-import");
      if (!prepared) return Fail(prepared.error);
      std::cout << prepared.directory.string() << '\n';
      return 0;
    }
    return Fail("the client version is not exact-supported");
  }
  if (command == "rollback") {
    if (argc != 2) return 2;
    const auto rolled_back = store.Rollback();
    if (!rolled_back) return Fail(rolled_back.error);
    std::cout << rolled_back.payload_id << '\n';
    return 0;
  }
  if (command != "update") {
    Usage(std::cerr);
    return 2;
  }
  nightcap::update::UpdateRequest request;
  request.progress_fd = ProgressDescriptor();
  for (int index = 2; index < argc; ++index) {
    const std::string_view option = argv[index];
    if (option == "--startup-preflight") {
      request.startup_preflight = true;
    } else if (option == "--no-latest-check") {
      request.check_latest = false;
    } else if (option == "--download-only") {
      request.download_only = true;
    } else if (option == "--skip-canary") {
      request.run_canary = false;
    } else if (option == "--force-run-latest") {
      request.force_run_latest = true;
    } else {
      std::cerr << "[native-updater] unknown option: " << option << '\n';
      return 2;
    }
  }
  if (request.force_run_latest &&
      (request.startup_preflight || request.download_only ||
       !request.check_latest || !request.run_canary)) {
    std::cerr << "[native-updater] --force-run-latest cannot be combined with "
                 "--startup-preflight, --download-only, --no-latest-check, or "
                 "--skip-canary\n";
    return 2;
  }
  if (request.download_only) {
    int parent = 0;
    if (const auto value = Environment("NIGHTCAP_UPDATE_PARENT_PID")) {
      std::from_chars(value->data(), value->data() + value->size(), parent);
    }
    if (!nightcap::update::EnterBackgroundUpdateMode(parent)) return 0;
  }
  if (request.force_run_latest) {
    std::cerr << "[native-updater] WARNING: latest Roblox will run once without "
                 "approval and will not become the active payload\n";
  }
  const nightcap::update::UpdateResult updated =
      nightcap::update::RunUpdate(paths, request);
  for (const std::string& warning : updated.warnings) {
    std::cerr << "[native-updater] warning: " << warning << '\n';
  }
  if (!updated) return Fail(updated.error);
  if (!updated.message.empty()) {
    std::cerr << "[native-updater] " << updated.message << '\n';
  }
  // Still exits zero so the session launches, but the user has to be told:
  // it is the Roblox servers, not Nightcap, that will refuse the join.
  if (updated.stale) {
    std::cerr << "[native-updater] warning: the active Roblox payload is out "
                 "of date and joining an experience can be refused\n";
  }
  if (!updated.payload_id.empty()) std::cout << updated.payload_id << '\n';
  return 0;
}
