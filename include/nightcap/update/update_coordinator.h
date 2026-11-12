// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_UPDATE_UPDATE_COORDINATOR_H_
#define NIGHTCAP_UPDATE_UPDATE_COORDINATOR_H_

#include <filesystem>
#include <string>
#include <vector>

#include "nightcap/update/client_bundle.h"
#include "nightcap/update/client_provider.h"
#include "nightcap/update/compatibility_catalog.h"
#include "nightcap/update/payload_store.h"
#include "nightcap/update/readiness_canary.h"

namespace nightcap::update {

struct UpdatePaths {
  std::filesystem::path config_file;
  std::filesystem::path data_root;
  std::filesystem::path cache_root;
  std::filesystem::path state_root;
  std::filesystem::path compatibility_manifest;
  std::filesystem::path system_root;
  std::filesystem::path runtime_binary;
  // Optional packaging wrapper; runtime_binary identifies the actual ELF.
  std::filesystem::path runtime_launcher;
};

struct UpdateRequest {
  bool startup_preflight = false;
  bool check_latest = true;
  bool run_canary = true;
  bool download_only = false;
  // Explicit manual escape hatch. It launches Roblox's latest client once
  // and never promotes it into current.json.
  bool force_run_latest = false;
  int progress_fd = -1;
  CanarySpawn canary_spawn;
};

struct UpdateResult {
  bool changed = false;
  // A newer Roblox is published; Roblox's servers reject the active client.
  bool stale = false;
  std::string payload_id;
  std::string message;
  std::vector<std::string> warnings;
  std::string error;

  explicit operator bool() const { return error.empty(); }
};

// Best first. The installed payload is never a plan: it is the fallback, so a
// rejected candidate cannot pin the user to a version the catalog moved past.
struct UpdateCandidatePlan {
  ExpectedPayloadIdentity identity;
  // False for a build the catalog does not list: two test launches first.
  bool exact_supported = false;
  bool reuse_installed = false;
  std::string origin;
};

// `latest` is null when the provider could not be consulted. `current` is the
// runnable payload (empty when there is none) and `installed` is whatever the
// activation manifest points at, runnable or not.
std::vector<UpdateCandidatePlan> PlanUpdateCandidates(
    const std::vector<SupportedPayloadProfile>& profiles,
    const SupportedPayloadProfile& preferred, const ProviderVersion* latest,
    const PayloadStoreResult& current, const PayloadStoreResult& installed);

UpdateResult RunUpdate(const UpdatePaths& paths, const UpdateRequest& request,
                       const ClientProvider* source = nullptr);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_UPDATE_COORDINATOR_H_
