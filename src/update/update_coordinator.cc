// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/update/update_coordinator.h"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "nightcap/update/client_bundle.h"
#include "nightcap/update/client_provider.h"
#include "nightcap/update/compatibility_catalog.h"
#include "nightcap/update/elf_build_id.h"
#include "nightcap/update/file_digest_record.h"
#include "nightcap/update/payload_integrity.h"
#include "nightcap/update/payload_store.h"
#include "nightcap/update/readiness_canary.h"
#include "nightcap/update/roblox_provider.h"
#include "nightcap/update/state_file.h"
#include "nightcap/update/unsafe_latest_runner.h"
#include "nightcap/update/update_config.h"

namespace nightcap::update {
namespace {

class UpdateLock final {
 public:
  UpdateLock(const std::filesystem::path& root, std::string* error) {
    std::error_code filesystem_error;
    std::filesystem::create_directories(root, filesystem_error);
    if (filesystem_error) {
      *error = "cannot create updater data root";
      return;
    }
    descriptor_ = open((root / ".native-update.lock").c_str(),
                       O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (descriptor_ < 0 || flock(descriptor_, LOCK_EX) != 0) {
      if (descriptor_ >= 0) close(descriptor_);
      descriptor_ = -1;
      *error = "cannot lock native updater";
    }
  }

  ~UpdateLock() {
    if (descriptor_ >= 0) close(descriptor_);
  }

  explicit operator bool() const { return descriptor_ >= 0; }

 private:
  int descriptor_ = -1;
};

void Progress(int descriptor, std::string_view message) {
  if (descriptor < 0) return;
  const std::string packet = "P" + std::string(message);
  (void)send(descriptor, packet.data(), packet.size(), MSG_NOSIGNAL);
}

bool TraceFlagEnabled(const char* name) {
  const char* value = std::getenv(name);
  return value != nullptr && value[0] != '\0' && std::strcmp(value, "0") != 0;
}

bool UpdateTraceEnabled() {
  static const bool enabled = TraceFlagEnabled("NIGHTCAP_UPDATE_TRACE") ||
                              TraceFlagEnabled("NIGHTCAP_TRACE_ALL") ||
                              TraceFlagEnabled("NIGHTCAP_FULL_TRACE");
  return enabled;
}

// A first install downloads, verifies, canaries, and promotes several hundred
// MiB. Without a per-stage breakdown there is no way to tell which stage owns
// the wall-clock time, so the timer reports one line per stage on request.
class StageTimer final {
 public:
  explicit StageTimer(std::string name)
      : name_(std::move(name)), start_(std::chrono::steady_clock::now()) {}

  ~StageTimer() { Report(); }

  StageTimer(const StageTimer&) = delete;
  StageTimer& operator=(const StageTimer&) = delete;

  void Report() {
    if (name_.empty()) return;
    if (UpdateTraceEnabled()) {
      const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - start_);
      std::fprintf(stderr, "  [update] %s %lld ms\n", name_.c_str(),
                   static_cast<long long>(elapsed.count()));
    }
    name_.clear();
  }

 private:
  std::string name_;
  std::chrono::steady_clock::time_point start_;
};

// The update lock is held, so no live run owns one of these.
void RemoveStaleWorkspaces(const std::filesystem::path& parent) {
  std::error_code filesystem_error;
  std::vector<std::filesystem::path> stale;
  std::filesystem::directory_iterator iterator(
      parent, std::filesystem::directory_options::none, filesystem_error);
  const std::filesystem::directory_iterator end;
  while (!filesystem_error && iterator != end) {
    if (iterator->path().filename().string().rfind(".update-", 0) == 0) {
      stale.push_back(iterator->path());
    }
    iterator.increment(filesystem_error);
  }
  for (const std::filesystem::path& entry : stale) {
    std::error_code ignored;
    std::filesystem::remove_all(entry, ignored);
  }
}

std::filesystem::path UniqueDirectory(const std::filesystem::path& parent,
                                      std::string* error) {
  std::error_code filesystem_error;
  std::filesystem::create_directories(parent, filesystem_error);
  if (filesystem_error) {
    *error = "cannot create native updater cache";
    return {};
  }
  std::string pattern = (parent / ".update-XXXXXX").string();
  std::vector<char> mutable_pattern(pattern.begin(), pattern.end());
  mutable_pattern.push_back('\0');
  char* created = mkdtemp(mutable_pattern.data());
  if (created == nullptr) {
    *error = "cannot create native updater workspace";
    return {};
  }
  return created;
}

std::filesystem::path DigestRecords(const UpdatePaths& paths) {
  return paths.cache_root.empty()
             ? std::filesystem::path()
             : paths.cache_root / kFileDigestRecordDirectory;
}

ProviderVersion StoredVersion(const nlohmann::json& value) {
  if (!value.is_object() || !value.contains("version_name") ||
      !value["version_name"].is_string() ||
      !value.contains("client_version") ||
      !value["client_version"].is_string())
    return {};
  return {value["version_name"].get<std::string>(),
          value["client_version"].get<std::string>(),
          {}};
}

bool Newer(std::string_view left, std::string_view right) {
  if (left.empty()) return false;
  return right.empty() || CompareVersionNames(left, right) > 0;
}

struct Candidate {
  PayloadStoreResult staged;
  ExpectedPayloadIdentity identity;
  bool exact_supported = false;
  std::string error;

  explicit operator bool() const { return error.empty() && staged; }
};

// Without `verify` only the layout and metadata are read. Verification
// remembers the executable's digest under the cache root, so a candidate the
// background check already hashed is not hashed again until it changes.
Candidate FindStagedCandidate(const UpdatePaths& paths,
                              const ExpectedPayloadIdentity& identity,
                              bool exact_supported, bool verify = true) {
  Candidate result;
  const std::filesystem::path payloads = paths.data_root / "payloads";
  std::error_code filesystem_error;
  std::filesystem::directory_iterator iterator(
      payloads, std::filesystem::directory_options::none, filesystem_error);
  const std::filesystem::directory_iterator end;
  while (!filesystem_error && iterator != end) {
    const auto status = iterator->symlink_status(filesystem_error);
    if (filesystem_error) break;
    if (std::filesystem::is_directory(status) &&
        !std::filesystem::is_symlink(status)) {
      const PayloadIntegrityResult payload =
          InspectPreparedPayload(iterator->path());
      if (payload && payload.payload_id == iterator->path().filename() &&
          payload.metadata.version_name == identity.version_name &&
          payload.metadata.client_version == identity.client_version &&
          (!identity.exact_build_id.has_value() ||
           payload.metadata.build_id == *identity.exact_build_id)) {
        if (!result.staged.payload_id.empty()) {
          // Two stored builds of one version: only a download can say which.
          return {};
        }
        result.identity = identity;
        result.exact_supported = exact_supported;
        result.staged.payload_id = payload.payload_id;
        result.staged.payload_directory = iterator->path();
        result.staged.version_name = payload.metadata.version_name;
        result.staged.client_version = payload.metadata.client_version;
        result.staged.build_id = payload.metadata.build_id;
      }
    }
    iterator.increment(filesystem_error);
  }
  if (filesystem_error) return {};
  if (verify && result.staged &&
      !VerifyPreparedPayload(result.staged.payload_directory,
                             DigestRecords(paths))) {
    return {};
  }
  return result;
}

std::filesystem::path RejectionMarker(const UpdatePaths& paths,
                                      const Candidate& candidate) {
  if (!candidate.staged || paths.runtime_binary.empty()) return {};
  const BuildIdResult runtime = ReadElfBuildId(paths.runtime_binary.string());
  if (!runtime) return {};
  // The manifest without its activation time, which changes each time another
  // build sharing this data re-activates the same payload.
  std::string active;
  {
    std::ifstream input(paths.data_root / "current.json");
    nlohmann::json manifest = nlohmann::json::parse(input, nullptr, false);
    if (manifest.is_object()) {
      manifest.erase("activated_at_epoch");
      active = HashText(manifest.dump());
    } else {
      active = HashRegularFile(paths.data_root / "current.json");
    }
  }
  const std::string fingerprint =
      HashRegularFile(paths.compatibility_manifest) + active;
  return paths.data_root / "rejections" /
         (candidate.staged.payload_id + "-" + runtime.build_id + "-" +
          HashText(fingerprint, 16) + ".txt");
}

bool RejectedForRuntime(const UpdatePaths& paths, const Candidate& candidate) {
  const std::filesystem::path marker = RejectionMarker(paths, candidate);
  if (marker.empty()) return false;
  std::error_code filesystem_error;
  const auto status = std::filesystem::symlink_status(marker, filesystem_error);
  if (filesystem_error || !std::filesystem::is_regular_file(status) ||
      std::filesystem::is_symlink(status))
    return false;
  const auto modified =
      std::filesystem::last_write_time(marker, filesystem_error);
  return !filesystem_error &&
         std::filesystem::file_time_type::clock::now() - modified <
             std::chrono::hours(6);
}

void RecordRejection(const UpdatePaths& paths, const Candidate& candidate,
                     std::string_view reason) {
  const std::filesystem::path marker = RejectionMarker(paths, candidate);
  if (marker.empty()) return;
  std::error_code filesystem_error;
  std::filesystem::create_directories(marker.parent_path(), filesystem_error);
  if (filesystem_error) return;
  const int descriptor =
      open(marker.c_str(),
           O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (descriptor < 0) return;
  std::string contents(reason.substr(0, 4096));
  contents.push_back('\n');
  std::size_t offset = 0;
  while (offset < contents.size()) {
    const ssize_t bytes =
        write(descriptor, contents.data() + offset, contents.size() - offset);
    if (bytes < 0 && errno == EINTR) continue;
    if (bytes <= 0) break;
    offset += static_cast<std::size_t>(bytes);
  }
  (void)fsync(descriptor);
  close(descriptor);
}

Candidate DownloadCandidate(const ClientProvider* provider, PayloadStore* store,
                            const ExpectedPayloadIdentity& identity,
                            bool exact_supported, const UpdatePaths& paths,
                            const std::filesystem::path& workspace,
                            int progress_fd) {
  Candidate result;
  result.identity = identity;
  result.exact_supported = exact_supported;
  Progress(progress_fd, "Downloading Roblox...");
  StageTimer download_timer("download-and-verify");
  const std::filesystem::path archives =
      paths.cache_root / "downloads/native-updater/archives";
  const std::filesystem::path download_directory =
      archives / identity.client_version;
  {
    std::error_code ignored;
    std::vector<std::filesystem::path> stale;
    for (std::filesystem::directory_iterator iterator(archives, ignored), end;
         !ignored && iterator != end; iterator.increment(ignored)) {
      if (iterator->path() != download_directory)
        stale.push_back(iterator->path());
    }
    for (const auto& entry : stale) std::filesystem::remove_all(entry, ignored);
  }
  PreparedPayload prepared;
  std::size_t preparation = 0;
  const ProviderDownloadResult downloaded = provider->DownloadVerified(
      ProviderVersion{identity.version_name, identity.client_version, {}},
      download_directory, progress_fd,
      [&](const ProviderDownloadResult& fetched) {
        Progress(progress_fd, "Verifying Roblox...");
        prepared = PreparePayloadFromArchive(
            fetched.archives.front(), identity,
            workspace / ("prepare-" + std::to_string(++preparation)),
            fetched.source);
        return prepared.error;
      });
  if (!downloaded) {
    result.error = downloaded.error;
    return result;
  }
  download_timer.Report();
  StageTimer stage_timer("stage");
  result.staged = store->Stage(prepared.directory);
  if (!result.staged) result.error = result.staged.error;
  if (result.staged) {
    std::error_code ignored;
    std::filesystem::remove_all(download_directory, ignored);
  }
  return result;
}

std::filesystem::path RuntimeLauncher(const UpdatePaths& paths) {
  return paths.runtime_launcher.empty() ? paths.runtime_binary
                                        : paths.runtime_launcher;
}

UpdateResult RunUnsafeLatest(
    const UpdatePaths& paths, const UpdateRequest& request,
    const std::vector<SupportedPayloadProfile>& profiles, PayloadStore* store,
    const ClientProvider& provider) {
  UpdateResult result;
  if (request.startup_preflight || !request.check_latest) {
    result.error =
        "unsafe latest launch requires an explicit latest-version check";
    return result;
  }

  Progress(request.progress_fd, "Checking latest Roblox...");
  const ProviderVersion latest = [&] {
    StageTimer timer("check-latest");
    return provider.CheckLatest();
  }();
  if (!latest) {
    result.error = "cannot check latest Roblox for unsafe launch: " +
                   latest.error;
    return result;
  }

  std::string workspace_error;
  const std::filesystem::path workspace = UniqueDirectory(
      paths.cache_root / "downloads/native-updater", &workspace_error);
  if (!workspace_error.empty()) {
    result.error = workspace_error;
    return result;
  }
  std::error_code filesystem_error;
  const auto cleanup = [&]() {
    std::filesystem::remove_all(workspace, filesystem_error);
  };

  ExpectedPayloadIdentity identity;
  identity.version_name = latest.version_name;
  identity.client_version = latest.client_version;
  const std::optional<SupportedPayloadProfile> exact = FindSupportedProfile(
      profiles, identity.version_name, identity.client_version);
  if (exact.has_value()) identity.exact_build_id = exact->build_id;
  Candidate candidate = FindStagedCandidate(paths, identity, exact.has_value());
  if (!candidate) {
    candidate = DownloadCandidate(&provider, store, identity, exact.has_value(),
                                  paths, workspace / "candidate",
                                  request.progress_fd);
  }
  if (!candidate) {
    result.error = "cannot prepare latest Roblox for unsafe launch: " +
                   candidate.error;
    cleanup();
    return result;
  }

  // The payload stays staged for inspection, but this path must never promote
  // it or alter the normal current payload.
  UnsafeLatestRunOptions launch;
  launch.runtime_binary = RuntimeLauncher(paths);
  launch.payload_directory = candidate.staged.payload_directory;
  launch.system_root = paths.system_root;
  Progress(request.progress_fd, "Launching unapproved latest Roblox...");
  const UnsafeLatestRunResult launched = RunUnsafeLatestCandidate(launch);
  result.payload_id = candidate.staged.payload_id;
  if (!launched) {
    result.error = "unsafe latest Roblox " + candidate.staged.version_name +
                   " did not complete: " + launched.error;
    cleanup();
    return result;
  }
  result.message = "unsafe latest Roblox " + candidate.staged.version_name +
                   " exited successfully; active payload was not changed";
  cleanup();
  return result;
}

// A catalog-listed build needs no launch: its bytes are the ones Nightcap was
// released against. Any other build passes two.
bool RunCandidateCanaries(const UpdatePaths& paths, const Candidate& candidate,
                          bool run_canary, int progress_fd,
                          const CanarySpawn& spawn,
                          std::array<std::filesystem::path, 2>* logs,
                          std::string* error, bool* retryable) {
  *retryable = false;
  if (candidate.exact_supported) return true;
  if (!run_canary) {
    *error = "an unlisted Roblox build cannot become current without its "
             "test launches";
    return false;
  }
  for (std::size_t index = 0; index < logs->size(); ++index) {
    Progress(progress_fd, "Testing latest Roblox (" +
                              std::to_string(index + 1) + "/2)...");
    CanaryOptions canary;
    canary.runtime_binary = RuntimeLauncher(paths);
    canary.payload_directory = candidate.staged.payload_directory;
    canary.system_root = paths.system_root;
    canary.cache_root = paths.cache_root;
    canary.state_root = paths.state_root;
    canary.spawn = spawn;
    const CanaryResult canary_result = [&] {
      StageTimer timer("canary[" + std::to_string(index + 1) + "/2]");
      return RunReadinessCanary(canary);
    }();
    if (!canary_result) {
      *retryable = canary_result.spawn_error == EAGAIN;
      *error = canary_result.error;
      if (!canary_result.log_path.empty()) {
        *error += "; log: " + canary_result.log_path.string();
      }
      return false;
    }
    (*logs)[index] = canary_result.log_path;
  }
  return true;
}

PayloadStoreResult PromoteCandidate(const UpdatePaths& paths,
                                    const UpdateRequest& request,
                                    const Candidate& candidate,
                                    PayloadStore* store, std::string* error,
                                    bool* retryable) {
  *retryable = false;
  std::array<std::filesystem::path, 2> logs;
  if (!RunCandidateCanaries(paths, candidate, request.run_canary,
                            request.progress_fd, request.canary_spawn, &logs,
                            error, retryable)) {
    return {};
  }
  Progress(request.progress_fd, "Installing Roblox...");
  StageTimer promote_timer("promote");
  PayloadStoreResult promoted =
      candidate.exact_supported
          ? store->Promote(candidate.staged.payload_id)
          : store->PromoteProbation(candidate.staged.payload_id, logs);
  if (!promoted) *error = promoted.error;
  return promoted;
}

std::string PlanDescription(const UpdateCandidatePlan& plan) {
  return "Roblox " + plan.identity.version_name + " (" +
         plan.identity.client_version + ")";
}

// Called only once an install is known good; keeps the rollback target.
std::string CollectSupersededPayloads(PayloadStore* store,
                                      const std::vector<std::string>& keep) {
  if (TraceFlagEnabled("NIGHTCAP_KEEP_OLD_PAYLOADS")) return {};
  const PayloadGarbageResult collected = store->CollectGarbage(keep);
  if (!collected || collected.removed.empty()) return {};
  return "; freed " +
         std::to_string(collected.freed_bytes / (1024ULL * 1024ULL)) +
         " MiB from " + std::to_string(collected.removed.size()) +
         " superseded payload" + (collected.removed.size() == 1 ? "" : "s");
}

}  // namespace

std::vector<UpdateCandidatePlan> PlanUpdateCandidates(
    const std::vector<SupportedPayloadProfile>& profiles,
    const SupportedPayloadProfile& preferred, const ProviderVersion* latest,
    const PayloadStoreResult& current, const PayloadStoreResult& installed) {
  std::vector<UpdateCandidatePlan> plans;
  const std::string runnable_version =
      current ? current.version_name : std::string();
  if (latest != nullptr && *latest &&
      Newer(latest->version_name, runnable_version)) {
    UpdateCandidatePlan plan;
    plan.identity.version_name = latest->version_name;
    plan.identity.client_version = latest->client_version;
    const std::optional<SupportedPayloadProfile> exact = FindSupportedProfile(
        profiles, latest->version_name, latest->client_version);
    if (exact.has_value()) plan.identity.exact_build_id = exact->build_id;
    plan.exact_supported = exact.has_value();
    plan.reuse_installed = installed &&
                           installed.version_name == latest->version_name &&
                           installed.client_version == latest->client_version &&
                           !installed.approval_receipt.empty();
    plan.origin = "provider latest";
    plans.push_back(std::move(plan));
  }
  // Without this step a rejected latest candidate leaves the user on whatever
  // ancient payload they had, fixable only by deleting the store by hand.
  if (Newer(preferred.version_name, runnable_version)) {
    if (plans.empty() ||
        plans.front().identity.client_version != preferred.client_version) {
      UpdateCandidatePlan plan;
      plan.identity = ExactPayloadIdentity(preferred);
      plan.exact_supported = true;
      plan.origin = "supported catalog";
      plans.push_back(std::move(plan));
    }
  }
  return plans;
}

UpdateResult RunUpdate(const UpdatePaths& paths, const UpdateRequest& request,
                       const ClientProvider* source) {
  UpdateResult result;
  StageTimer total_timer("total");
  UpdateLock update_lock(paths.data_root, &result.error);
  if (!update_lock) return result;

  auto state = ReadStateFile(paths.data_root / "update.json");
  if (!state.is_object()) state = nlohmann::json::object();
  state["schema_version"] = 1;
  state["metadata_status"] = "unchecked";
  std::string supported_version;
  const auto save_phase = [&](std::string_view phase) {
    state["phase"] = phase;
    state["updated_at"] = std::time(nullptr);
    (void)WriteStateFile(paths.data_root / "update.json", state);
  };
  const auto finish = [&]() {
    PayloadStore store(paths.data_root, paths.compatibility_manifest,
                       paths.runtime_binary);
    const auto active = store.InspectCurrent();
    state["active"] =
        active ? nlohmann::json{{"payload_id", active.payload_id},
                                {"version_name", active.version_name},
                                {"client_version", active.client_version}}
               : nlohmann::json(nullptr);
    result.stale =
        active &&
        (Newer(supported_version, active.version_name) ||
         Newer(StoredVersion(state["latest_seen"]).version_name,
               active.version_name));
    state["message"] = result.message;
    state["error"] = result.error;
    state["stale"] = result.stale;
    if (!result)
      save_phase("error");
    else if (result.changed)
      save_phase(result.stale ? "blocked" : "current");
    else if (state["phase"] == "checking") {
      save_phase(state["metadata_status"] == "unavailable"
                     ? "metadata-unavailable"
                 : result.stale ? "blocked"
                                : "current");
    } else
      save_phase(state["phase"].get<std::string>());
    return result;
  };
  save_phase("checking");
  const UpdateConfigResult configured = LoadUpdateConfig(paths.config_file);
  result.warnings = configured.warnings;
  if (!configured) {
    result.error = configured.error;
    return finish();
  }
  const CompatibilityCatalogResult catalog =
      LoadCompatibilityCatalog(paths.compatibility_manifest);
  if (!catalog) {
    result.error = catalog.error;
    return finish();
  }
  const auto preferred = PreferredSupportedProfile(catalog.profiles);
  if (!preferred.has_value()) {
    result.error = "no preferred supported Roblox profile is available";
    return finish();
  }
  supported_version = preferred->version_name;

  PayloadStore store(paths.data_root, paths.compatibility_manifest,
                     paths.runtime_binary);
  const PayloadStoreResult current =
      request.download_only ? store.InspectCurrent()
                            : store.VerifyCurrent(DigestRecords(paths));
  PayloadStoreResult installed = current;
  if (!current && !current.payload_id.empty() &&
      !current.approval_receipt.empty()) {
    // The bytes verified and only the approval failed; test launches renew
    // it without a download.
    installed.error.clear();
  } else if (!current) {
    installed = store.InspectCurrent();
  }
  const RobloxProvider roblox;
  const ClientProvider& provider = source != nullptr ? *source : roblox;
  if (request.force_run_latest) {
    UpdateResult unsafe =
        RunUnsafeLatest(paths, request, catalog.profiles, &store, provider);
    unsafe.warnings = std::move(result.warnings);
    result = std::move(unsafe);
    return finish();
  }
  if (!configured.config.automatic &&
      (request.startup_preflight || request.download_only)) {
    save_phase("disabled");
    if (current || request.download_only) {
      result.payload_id = current.payload_id;
      result.message = "automatic Roblox updates are disabled";
      return finish();
    }
    // A newer build sharing this data, such as the nightly, can leave a
    // Roblox version this build cannot run. Go back to the version before it.
    if (const PayloadStoreResult previous = store.Rollback(); previous) {
      const PayloadStoreResult verified =
          store.VerifyCurrent(DigestRecords(paths));
      if (verified) {
        result.payload_id = verified.payload_id;
        result.changed = true;
        result.message =
            "automatic Roblox updates are disabled; using the installed "
            "Roblox " + verified.version_name + " this version supports";
        return finish();
      }
    }
    result.error =
        "no runnable payload is installed and automatic updates are disabled";
    return finish();
  }
  std::optional<ProviderVersion> latest_version;
  if (request.startup_preflight) state["metadata_status"] = "deferred";
  if (request.check_latest && !request.startup_preflight) {
    Progress(request.progress_fd, "Checking Roblox...");
    const ProviderVersion latest = [&] {
      StageTimer timer("check-latest");
      return provider.CheckLatest();
    }();
    state["checked_at"] = std::time(nullptr);
    if (latest) {
      state["metadata_status"] = "available";
      latest_version = latest;
      if (!Newer(StoredVersion(state["latest_seen"]).version_name,
                 latest.version_name)) {
        state["latest_seen"] = {{"version_name", latest.version_name},
                                {"client_version", latest.client_version}};
      }
    } else {
      state["metadata_status"] = "unavailable";
      result.warnings.push_back("update metadata is temporarily unavailable: " +
                                latest.error);
    }
  }
  const ProviderVersion downloaded = StoredVersion(state["latest_downloaded"]);
  if (downloaded &&
      (!latest_version ||
       Newer(downloaded.version_name, latest_version->version_name)) &&
      (!request.startup_preflight || current ||
       FindSupportedProfile(catalog.profiles, downloaded.version_name,
                            downloaded.client_version))) {
    const ExpectedPayloadIdentity identity{
        downloaded.version_name, downloaded.client_version, {}};
    if (FindStagedCandidate(paths, identity, false, false))
      latest_version = downloaded;
  }
  if (request.download_only && !latest_version) {
    result.payload_id = current.payload_id;
    result.message = "cannot discover a newer Roblox release";
    return finish();
  }
  // Startup skips discovery, so with nothing newer downloaded it only needs
  // the preferred supported version.
  const bool nothing_newer =
      latest_version
          ? !Newer(latest_version->version_name, current.version_name)
          : request.startup_preflight;
  if (current && nothing_newer &&
      !Newer(preferred->version_name, current.version_name)) {
    result.payload_id = current.payload_id;
    result.message = "Roblox " + current.version_name + " is installed";
    if (!request.download_only) {
      std::vector<std::string> keep;
      if (downloaded && state["latest_downloaded"].contains("payload_id") &&
          state["latest_downloaded"]["payload_id"].is_string()) {
        keep.push_back(
            state["latest_downloaded"]["payload_id"].get<std::string>());
      }
      result.message += CollectSupersededPayloads(&store, keep);
    }
    return finish();
  }
  const std::vector<UpdateCandidatePlan> plans = PlanUpdateCandidates(
      catalog.profiles, *preferred,
      latest_version.has_value() ? &*latest_version : nullptr, current,
      installed);
  if (plans.empty()) {
    if (!current) {
      result.error = "no Roblox payload is available to install";
      return finish();
    }
    result.payload_id = current.payload_id;
    result.message = "installed Roblox " + current.version_name + " (" +
                     current.client_version + ") remains installed";
    return finish();
  }

  RemoveStaleWorkspaces(paths.cache_root / "downloads/native-updater");
  const std::filesystem::path workspace = UniqueDirectory(
      paths.cache_root / "downloads/native-updater", &result.error);
  if (!result.error.empty()) return finish();
  std::error_code filesystem_error;
  const auto cleanup = [&]() {
    std::filesystem::remove_all(workspace, filesystem_error);
  };

  std::string blocked;
  std::size_t attempt = 0;
  // Includes a rejected payload: it stays staged so the next launch
  // recognises it instead of downloading it again.
  std::vector<std::string> examined;
  for (const UpdateCandidatePlan& plan : plans) {
    const std::string description = PlanDescription(plan);
    ++attempt;
    Candidate candidate;
    if (plan.reuse_installed) {
      candidate.staged = installed;
      candidate.identity = plan.identity;
      candidate.exact_supported = plan.exact_supported;
    } else {
      candidate =
          FindStagedCandidate(paths, plan.identity, plan.exact_supported);
      if (!candidate) {
        save_phase("downloading");
        candidate = DownloadCandidate(
            &provider, &store, plan.identity, plan.exact_supported, paths,
            workspace / ("candidate-" + std::to_string(attempt)),
            request.progress_fd);
      }
    }
    if (!candidate) {
      save_phase("blocked");
      blocked = description + " could not be prepared: " + candidate.error;
      continue;
    }
    examined.push_back(candidate.staged.payload_id);
    if (!Newer(StoredVersion(state["latest_downloaded"]).version_name,
               candidate.staged.version_name)) {
      state["latest_downloaded"] = {
          {"payload_id", candidate.staged.payload_id},
          {"version_name", candidate.staged.version_name},
          {"client_version", candidate.staged.client_version}};
    }
    const bool rejected =
        (request.startup_preflight || request.download_only) && current &&
        RejectedForRuntime(paths, candidate);
    if (request.download_only && !rejected) {
      result.payload_id = current.payload_id;
      result.message = "Roblox " + candidate.staged.version_name +
                       " is downloaded for the next launch";
      save_phase("ready");
      cleanup();
      return finish();
    }
    if (rejected) {
      blocked = description + " already failed its test launch with this "
                              "Nightcap";
      continue;
    }

    save_phase("verifying");
    std::string candidate_error;
    bool retryable = false;
    const PayloadStoreResult promoted = PromoteCandidate(
        paths, request, candidate, &store, &candidate_error, &retryable);
    if (candidate_error.empty() && promoted) {
      result.changed = !current || current.payload_id != promoted.payload_id;
      result.payload_id = promoted.payload_id;
      result.message =
          candidate.exact_supported
              ? "installed Roblox " + promoted.version_name + " (" +
                    promoted.client_version + ")"
              : "Roblox " + promoted.version_name + " (" +
                    promoted.client_version +
                    ") passed two test launches and is current";
      if (!blocked.empty()) result.message += "; " + blocked;
      result.message += CollectSupersededPayloads(&store, examined);
      cleanup();
      return finish();
    }
    // EAGAIN means this machine could not start a process just now, which
    // says nothing about the client.
    if (!candidate_error.empty() && !retryable) {
      RecordRejection(paths, candidate, candidate_error);
    }
    blocked = description + " was rejected: " + candidate_error;
  }

  cleanup();
  if (!current) {
    result.error = "no Roblox payload could be installed; " + blocked;
    return finish();
  }
  save_phase("blocked");
  result.payload_id = current.payload_id;
  result.stale = latest_version.has_value() &&
                 Newer(latest_version->version_name, current.version_name);
  result.message = "kept Roblox " + current.version_name + " (" +
                   current.client_version + "); " + blocked;
  if (result.stale) {
    result.message += "; Roblox " + latest_version->version_name +
                      " is published, so this session can be rejected as "
                      "outdated";
  }
  return finish();
}

}  // namespace nightcap::update
