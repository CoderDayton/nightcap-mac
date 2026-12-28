// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_ROBLOX_STUDIO_PRODUCT_H_
#define NIGHTCAP_UPDATE_ROBLOX_STUDIO_PRODUCT_H_

#include <functional>
#include <map>
#include <string>

#include "update/core/product.h"
#include "update/core/store.h"
#include "update/roblox/provider.h"

namespace nightcap::update {

struct StudioEnvironment {
    Path config_file;
    Path data_root;
    // Caches the executable's hash between runs; empty hashes it every time.
    Path digest_cache;
    std::function<Result<ReleaseInfo>()> discover;
    std::function<Result<void>(RunContext& context, const Candidate& candidate, const Path& destination)> download;
    std::function<Result<std::uint64_t>(const ReleaseInfo& release)> measure;
    // True while Roblox Studio runs; its build then stays until an update after it closes.
    std::function<bool()> in_use;
};

// Roblox Studio for Mac. It has no compatibility catalog or test launch yet: a download that unpacks and verifies
// becomes current, starting it never updates it, and at 1.1 GB a build it keeps no rollback.
class StudioProduct final : public Product {
public:
    explicit StudioProduct(StudioEnvironment environment);

    std::string Name() const override { return "studio"; }
    std::string DisplayName() const override { return std::string(kStudioClient.display); }
    Path StoreRoot() const override { return env_.data_root; }
    Path ConfigFile() const override { return env_.config_file; }
    bool IsPayloadId(std::string_view id) const override;
    int Compare(std::string_view a, std::string_view b) const override;

    Result<void> LoadPolicy(RunContext&) override { return {}; }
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
    CleanupTally CleanStale(RunContext&) override { return {}; }
    bool InUse(RunContext&) override { return env_.in_use && env_.in_use(); }
    bool StaleBlocks() const override { return false; }
    std::string StaleWarning() const override {
        return "a newer Roblox Studio is out; run nightcap-updater update --product studio";
    }
    void CollectExtras(RunContext&) override {}

    Store OpenStore(std::chrono::milliseconds lock_wait, std::function<void()> on_busy = {}) const;
    Result<PayloadSummary> VerifyCurrent(const Store& store) const;
    // Never kRequired.
    Assessment Assess(const Store& store, bool online) const;

private:
    StudioEnvironment env_;
    std::map<std::string, std::string> verified_trees_;
};

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_ROBLOX_STUDIO_PRODUCT_H_
