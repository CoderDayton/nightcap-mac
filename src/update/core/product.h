// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_PRODUCT_H_
#define NIGHTCAP_UPDATE_PRODUCT_H_

#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/update/update_config.h"
#include "update/core/progress.h"
#include "update/core/store.h"
#include "update/io/util.h"

namespace nightcap::update {

struct RunOptions {
    bool startup_preflight = false;
    bool no_latest_check = false;
    bool skip_canary = false;
    // Started without a click: keeps a rollback and skips builds that already failed their test launch.
    bool automatic = false;
};

struct PayloadSummary {
    std::string payload_id;
    std::string version_name;
    std::string client_version;

    nlohmann::json ToJson() const;
    static std::optional<PayloadSummary> FromJson(const nlohmann::json& value);
};

struct ReleaseInfo {
    std::string version_name;
    std::string client_version;
    std::string url;
    std::vector<std::string> allowed_hosts;
    std::uint64_t max_bytes = 0;
    std::optional<std::uint64_t> expected_size;
    std::optional<std::string> expected_sha256;
};

struct Candidate {
    ReleaseInfo release;
    bool listed = false;
};

struct StagedPayload {
    PayloadSummary summary;
    Path directory;
};

enum class CheckKind { kPass, kFail, kRetryLater };

struct CheckResult {
    CheckKind kind = CheckKind::kFail;
    std::string reason;
    Path log_path;
    std::string log_sha256;
    std::chrono::milliseconds elapsed{0};
};

enum class AcceptKind { kListed, kNeedsCheck, kRejected };

struct Acceptance {
    AcceptKind kind = AcceptKind::kRejected;
    std::string reason;
};

struct RunContext {
    RunOptions options;
    const Store* store = nullptr;
    Progress* progress = nullptr;
    Path state_path;
    Path cache_dir;
    UpdateConfig config;
};

struct Plan {
    bool finished = false;
    bool failed = false;
    std::string message;
    std::string phase = "current";
    bool run_gc = false;
    std::vector<Candidate> candidates;
    std::optional<PayloadSummary> current;
    std::optional<ReleaseInfo> latest;
};

struct CleanupTally {
    std::size_t count = 0;
    std::uint64_t bytes = 0;
};

class Product {
public:
    virtual ~Product() = default;

    virtual std::string Name() const = 0;
    virtual std::string DisplayName() const = 0;
    virtual Path StoreRoot() const = 0;
    virtual Path ConfigFile() const = 0;
    virtual bool IsPayloadId(std::string_view id) const = 0;
    virtual int Compare(std::string_view a, std::string_view b) const = 0;

    virtual Result<void> LoadPolicy(RunContext& context) = 0;
    virtual Result<Plan> MakePlan(RunContext& context) = 0;
    virtual Result<std::optional<StagedPayload>> FindStaged(RunContext& context, const Candidate& candidate) = 0;
    virtual Path ArchivePath(RunContext& context, const Candidate& candidate) = 0;
    virtual Result<void> Download(RunContext& context, const Candidate& candidate, const Path& destination) = 0;
    virtual Result<StagedPayload> Unpack(RunContext& context, const Candidate& candidate, const Path& archive) = 0;
    virtual Acceptance Accept(RunContext& context, const StagedPayload& staged, const Candidate& candidate) = 0;
    virtual std::optional<std::string> PriorRejection(RunContext& context, const StagedPayload& staged) = 0;
    virtual void RecordRejection(RunContext& context, const StagedPayload& staged, const std::string& reason) = 0;
    virtual CheckResult ReadinessCheck(RunContext& context, const StagedPayload& staged, int run) = 0;
    virtual Result<std::string> RecordPass(RunContext& context, const StagedPayload& staged,
                                           const std::vector<CheckResult>& results) = 0;
    virtual Result<nlohmann::json> ManifestFor(RunContext& context, const StagedPayload& staged,
                                               const std::string& approval_path) = 0;
    virtual Result<void> VerifyForActivation(RunContext& context, const StagedPayload& staged,
                                             const std::string& approval_path) = 0;
    // Puts the payload in place outside the store before the store records it as current; Roblox runs from the store.
    virtual Result<void> Install(RunContext&, const StagedPayload&) { return {}; }
    // True when Install changes the system, so a later store failure cannot undo the update.
    virtual bool InstallsOutsideStore() const { return false; }
    // False: cleanup keeps only the current payload, and the product forgets the previous one in CollectExtras.
    virtual bool KeepsRollback() const { return true; }
    // Without a rollback, a running copy's build stays until an update after it closes.
    virtual bool InUse(RunContext&) { return false; }
    // Whether an out-of-date payload marks the update phase "blocked", and what the log says about it.
    virtual bool StaleBlocks() const { return true; }
    virtual std::string StaleWarning() const {
        return "the active " + DisplayName() + " payload is out of date and joining an experience can be refused";
    }
    virtual std::optional<PayloadSummary> ActiveSummary(RunContext& context) = 0;
    virtual bool IsStale(const std::optional<PayloadSummary>& active, const nlohmann::json& state) = 0;
    virtual CleanupTally CleanStale(RunContext& context) = 0;
    virtual void CollectExtras(RunContext& context) = 0;
};

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_PRODUCT_H_
