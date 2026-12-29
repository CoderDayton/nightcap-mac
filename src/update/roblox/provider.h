// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_ROBLOX_PROVIDER_H_
#define NIGHTCAP_UPDATE_ROBLOX_PROVIDER_H_

#include <functional>
#include <map>
#include <optional>
#include <string>

#include "update/core/product.h"
#include "update/roblox/canary.h"
#include "update/roblox/catalog.h"
#include "update/roblox/payload.h"

namespace nightcap::update {

struct RobloxEnvironment {
    Path config_file;
    Path data_root;
    Path cache_root;
    Path state_root;
    Path catalog_path;
    Path system_root;
    Path canary_launcher;
    std::function<Result<ReleaseInfo>()> discover;
    std::function<Result<void>(RunContext& context, const Candidate& candidate, const Path& destination)> download;
    // The size of a build's download.
    std::function<Result<std::uint64_t>(const ReleaseInfo& release)> measure;
    CanaryRunner canary_runner;
    EnvironmentReader environment;
};

Result<ReleaseInfo> ParseDiscoveryResponse(std::string_view body, const ClientKind& kind = kPlayerClient);
ReleaseInfo ReleaseFor(const std::string& version_name, const std::string& client_version,
                       const ClientKind& kind = kPlayerClient);
// Asks Roblox for the newest build of `kind`.
Result<ReleaseInfo> DiscoverRelease(const ClientKind& kind);
// Downloads a candidate's archive, reporting progress under `label`.
Result<void> DownloadRelease(RunContext& context, const Candidate& candidate, const Path& destination,
                             const std::string& label);

// The size of a build's download.
Result<std::uint64_t> MeasureRelease(const ReleaseInfo& release);

struct Assessment {
    RobloxState state = RobloxState::kMissing;
    std::string installed;
    std::string newest;
    // Roblox was asked but didn't answer; `newest` is the last build seen.
    bool stale = false;
    // The newest build's download, while none is installed and Roblox answered.
    std::optional<std::uint64_t> download_size;
};
struct AssessRequest {
    // Empty when no runnable build is installed.
    std::string installed;
    // Asks Roblox for its newest build; otherwise the last one seen is used.
    bool online = false;
    // See AssessRoblox; empty for an app that no version is too old for.
    std::optional<int> required_after;
    const ClientKind* kind = &kPlayerClient;
    const std::function<Result<ReleaseInfo>()>& discover;
    const std::function<Result<std::uint64_t>(const ReleaseInfo& release)>& measure;
};
// Never downloads.
Assessment AssessStore(const Store& store, const AssessRequest& request);

class RobloxProduct final : public Product {
public:
    explicit RobloxProduct(RobloxEnvironment environment);

    std::string Name() const override { return "roblox"; }
    std::string DisplayName() const override { return "Roblox"; }
    Path StoreRoot() const override { return env_.data_root; }
    Path ConfigFile() const override { return env_.config_file; }
    bool IsPayloadId(std::string_view id) const override { return IsRobloxPayloadId(id); }
    int Compare(std::string_view a, std::string_view b) const override { return CompareVersionNames(a, b); }

    Result<void> LoadPolicy(RunContext& context) override;
    Result<Plan> MakePlan(RunContext& context) override;
    Result<std::optional<StagedPayload>> FindStaged(RunContext& context, const Candidate& candidate) override;
    Path ArchivePath(RunContext& context, const Candidate& candidate) override;
    Result<void> Download(RunContext& context, const Candidate& candidate, const Path& destination) override;
    Result<StagedPayload> Unpack(RunContext& context, const Candidate& candidate, const Path& archive) override;
    Acceptance Accept(RunContext& context, const StagedPayload& staged, const Candidate& candidate) override;
    CheckResult ReadinessCheck(RunContext& context, const StagedPayload& staged, int run) override;
    Result<nlohmann::json> ManifestFor(RunContext& context, const StagedPayload& staged) override;
    Result<void> VerifyForActivation(RunContext& context, const StagedPayload& staged) override;
    std::optional<PayloadSummary> ActiveSummary(RunContext& context) override;
    bool IsStale(const std::optional<PayloadSummary>& active, const nlohmann::json& state) override;
    CleanupTally CleanStale(RunContext& context) override;
    void CollectExtras(RunContext& context) override;

    Store OpenStore(std::chrono::milliseconds lock_wait, std::function<void()> on_busy = {}) const;
    Result<void> LoadCatalogNow();
    const Catalog& catalog() const { return catalog_; }
    Result<ReleaseInfo> CheckLatest();
    Result<Assessment> Assess(const Store& store, bool online);
    Result<PayloadSummary> VerifyCurrent(const Store& store);
    Result<nlohmann::json> Status(const Store& store);
    Result<Path> PrepareClient(const Path& output, const Path& zip, const std::string& client_version);

private:
    struct Inspection {
        std::optional<nlohmann::json> manifest;
        std::optional<PayloadSummary> installed;
        std::optional<PayloadMetadata> metadata;
        bool runnable = false;
        std::string problem;
    };
    struct VerifiedTree {
        std::string executable_sha256;
        std::string tree_sha256;
        std::uint64_t file_count = 0;
    };

    Result<Inspection> Inspect(const Store& store);
    Path DigestCache() const { return env_.cache_root / "update" / "digests"; }
    CanaryConfig CanarySettings() const;

    RobloxEnvironment env_;
    Catalog catalog_;
    std::map<std::string, VerifiedTree> verified_;
    bool hidden_launches_ = true;
};

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_ROBLOX_PROVIDER_H_
