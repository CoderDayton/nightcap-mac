// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_NIGHTCAP_PRODUCT_H_
#define NIGHTCAP_UPDATE_NIGHTCAP_PRODUCT_H_

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "update/core/product.h"
#include "update/core/run_update.h"
#include "update/net/downloader.h"
#include "update/nightcap/install_method.h"
#include "update/nightcap/release.h"

namespace nightcap::update {

inline constexpr char kLatestReleaseUrl[] = "https://api.github.com/repos/CoderDayton/nightcap-mac/releases/latest";

struct NightcapEnvironment {
    Path config_file;
    Path data_root;
    std::string running_version;
    std::string public_key_pem;
    InstallMethod method;
    std::function<Result<std::string>(const DownloadRequest& request)> fetch;
    std::function<Result<void>(RunContext& context, const Candidate& candidate, const Path& destination)> download;
    // Exit status of `argv`, run with the launcher's terminal and desktop session.
    std::function<Result<int>(const std::vector<std::string>& argv)> run;
    std::function<std::int64_t()> now;
};

// What the launcher shows: this install, the newest release, and whether Nightcap can install it.
struct NightcapStatus {
    std::string installed;
    std::optional<std::string> latest;
    std::string page;
    InstallMethod method;
    std::int64_t checked_at = 0;
    bool newer = false;
    bool can_install = false;
    std::string note;

    nlohmann::json ToJson() const;
};

class NightcapProduct final : public Product {
public:
    explicit NightcapProduct(NightcapEnvironment environment);

    std::string Name() const override { return "nightcap"; }
    std::string DisplayName() const override { return "Nightcap"; }
    Path StoreRoot() const override { return env_.data_root / "self-update"; }
    Path ConfigFile() const override { return env_.config_file; }
    bool IsPayloadId(std::string_view id) const override;
    int Compare(std::string_view a, std::string_view b) const override;

    Result<void> LoadPolicy(RunContext& context) override;
    Result<Plan> MakePlan(RunContext& context) override;
    Result<std::optional<StagedPayload>> FindStaged(RunContext& context, const Candidate& candidate) override;
    Path ArchivePath(RunContext& context, const Candidate& candidate) override;
    Result<void> Download(RunContext& context, const Candidate& candidate, const Path& destination) override;
    Result<StagedPayload> Unpack(RunContext& context, const Candidate& candidate, const Path& archive) override;
    Acceptance Accept(RunContext& context, const StagedPayload& staged, const Candidate& candidate) override;
    std::optional<std::string> PriorRejection(RunContext&, const StagedPayload&) override { return std::nullopt; }
    void RecordRejection(RunContext&, const StagedPayload&, const std::string&) override {}
    CheckResult ReadinessCheck(RunContext&, const StagedPayload&, int) override;
    Result<std::string> RecordPass(RunContext&, const StagedPayload&, const std::vector<CheckResult>&) override {
        return std::string();
    }
    Result<nlohmann::json> ManifestFor(RunContext& context, const StagedPayload& staged,
                                       const std::string& approval_path) override;
    Result<void> VerifyForActivation(RunContext& context, const StagedPayload& staged,
                                     const std::string& approval_path) override;
    Result<void> Install(RunContext& context, const StagedPayload& staged) override;
    bool InstallsOutsideStore() const override { return true; }
    std::optional<PayloadSummary> ActiveSummary(RunContext& context) override;
    bool IsStale(const std::optional<PayloadSummary>&, const nlohmann::json&) override { return false; }
    CleanupTally CleanStale(RunContext& context) override;
    void CollectExtras(RunContext& context) override;

    // Asks GitHub. When it can't be reached (or refuses: 60 unauthenticated requests an hour per address), the last
    // answer stands in, unless `force`.
    Result<NightcapStatus> Check(bool force);

    // A run that ended with a release newer than the running one in place, by this run or an earlier one.
    bool Updated(const RunOutcome& outcome) const;

private:
    struct Verified {
        NightcapRelease release;
        std::string asset;
        std::string sha256;
    };

    Path LatestFile() const { return StoreRoot() / "latest.json"; }
    Result<NightcapRelease> FetchLatest();
    Result<Verified> VerifyRelease(const NightcapRelease& release);
    std::string PayloadId(const std::string& version) const;
    Result<void> InstallAppImage(const Path& file);
    Result<void> InstallPackage(const Path& file);

    NightcapEnvironment env_;
    std::optional<Verified> planned_;
};

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_NIGHTCAP_PRODUCT_H_
