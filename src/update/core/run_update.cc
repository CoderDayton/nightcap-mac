// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/core/run_update.h"

#include <fcntl.h>
#include <sys/resource.h>
#include <unistd.h>

#include <cstdlib>
#include <set>

#include "nightcap/runtime/env.h"
#include "update/io/file_lock.h"
#include "update/core/state_file.h"

namespace nightcap::update {

nlohmann::json PayloadSummary::ToJson() const {
    return {{"payload_id", payload_id}, {"version_name", version_name}, {"client_version", client_version}};
}

std::optional<PayloadSummary> PayloadSummary::FromJson(const nlohmann::json& value) {
    if (!value.is_object()) return std::nullopt;
    PayloadSummary summary;
    for (const auto& [key, target] :
         {std::pair<const char*, std::string*>{"payload_id", &summary.payload_id},
          {"version_name", &summary.version_name},
          {"client_version", &summary.client_version}}) {
        const auto it = value.find(key);
        if (it == value.end() || !it->is_string()) return std::nullopt;
        *target = it->get<std::string>();
    }
    return summary;
}

std::chrono::milliseconds RunLockWait(const RunOptions&) { return std::chrono::minutes(10); }

namespace {

bool HasZipSignature(const Path& file) {
    const int fd = open(file.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    char head[4] = {};
    const ssize_t count = read(fd, head, sizeof(head));
    close(fd);
    return count == 4 && head[0] == 'P' && head[1] == 'K' && head[2] == 3 && head[3] == 4;
}

std::int64_t Millis(std::chrono::steady_clock::time_point since) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - since).count();
}

bool KeepOldPayloads() { return runtime::enabled(runtime::ProcessEnvironment(), "NIGHTCAP_KEEP_OLD_PAYLOADS"); }

class Runner {
public:
    Runner(Product& product, const RunOptions& options, const RunServices& services)
        : product_(product),
          options_(options),
          progress_(services.progress),
          display_(product.DisplayName()),
          store_(
              product.StoreRoot(), [&product](std::string_view id) { return product.IsPayloadId(id); },
              std::chrono::seconds(30),
              [this] { progress_.Send("Waiting for another " + display_ + " update to finish..."); }) {
        state_path_ = product.StoreRoot() / "update.json";
        context_.options = options;
        context_.store = &store_;
        context_.progress = &progress_;
        context_.state_path = state_path_;
        context_.cache_dir = services.cache_dir;
    }

    RunOutcome Run() {
        const auto started = std::chrono::steady_clock::now();
        RunOutcome outcome = Locked();
        if (TraceEnabled()) {
            rusage usage{};
            getrusage(RUSAGE_SELF, &usage);
            Log("  [update] total " + std::to_string(Millis(started)) + " ms (peak " +
                std::to_string(usage.ru_maxrss / 1024) + " MiB)");
        }
        return outcome;
    }

private:
    RunOutcome Locked() {
        RunOutcome outcome;
        if (auto made = MakeDirectories(product_.StoreRoot(), 0700); !made) return Fail(made.error().message, false);
        auto lock = AcquireFileLock(product_.StoreRoot() / ".native-update.lock", RunLockWait(options_), [this] {
            progress_.Send("Waiting for another " + display_ + " update to finish...");
        });
        if (!lock) return Fail(lock.error().message, false);
        if (!*lock) {
            outcome.message = "another update is running";
            Log("[native-updater] " + outcome.message);
            return outcome;
        }
        auto executed = Execute();
        if (!executed) return Fail(executed.error().message);
        return Finish();
    }

    RunOutcome Fail(const std::string& error, bool holds_lock = true) {
        RunOutcome outcome;
        outcome.exit_code = 1;
        outcome.message = error;
        if (holds_lock)
            (void)UpdateState(state_path_, [&](nlohmann::json& state) {
                state["phase"] = "error";
                state["error"] = error;
                state["message"] = error;
                state["updated_at"] = NowEpoch();
            });
        Log("[native-updater] " + error);
        return outcome;
    }

    RunOutcome Finish() {
        RunOutcome outcome;
        const auto active = product_.ActiveSummary(context_);
        const nlohmann::json state = LoadStateOrEmpty(state_path_);
        const bool stale = product_.IsStale(active, state);
        if (stale && phase_ == "current" && product_.StaleBlocks()) phase_ = "blocked";
        (void)UpdateState(state_path_, [&](nlohmann::json& value) {
            value["active"] = active ? active->ToJson() : nlohmann::json(nullptr);
            value["stale"] = stale;
            value["message"] = message_;
            value["error"] = "";
            value["phase"] = phase_;
            value["updated_at"] = NowEpoch();
        });
        Log("[native-updater] " + message_);
        if (stale) Log("[native-updater] warning: " + product_.StaleWarning());
        outcome.message = message_;
        outcome.installed_version = installed_version_;
        if (active) outcome.active_payload_id = active->payload_id;
        return outcome;
    }

    void SetPhase(const std::string& phase) {
        (void)UpdateState(state_path_, [&](nlohmann::json& state) {
            state["phase"] = phase;
            state["message"] = phase;
            state["error"] = "";
            state["updated_at"] = NowEpoch();
        });
    }

    void Trace(const std::string& stage, std::int64_t ms) {
        if (TraceEnabled()) Log("  [update] " + stage + " " + std::to_string(ms) + " ms");
    }

    std::string Label(const std::string& version, const std::string& client_version) const {
        return display_ + " " + version + " (" + client_version + ")";
    }

    Result<void> Execute() {
        progress_.Send("Checking " + display_ + "...");
        NIGHTCAP_TRY_VOID(store_.ResolveInterruptedPromotion());
        NIGHTCAP_TRY(stale, store_.RemoveStaleStages());
        const CleanupTally extra = product_.CleanStale(context_);
        const std::size_t removed = stale.count + extra.count;
        if (removed > 0) {
            Log("  [update] removed " + std::to_string(removed) + " stale workspace(s), " +
                std::to_string((stale.bytes + extra.bytes) / kMiB) + " MiB");
        }
        NIGHTCAP_TRY_VOID(WriteState([](nlohmann::json& state) {
            state["metadata_status"] = "unchecked";
            state["phase"] = "checking";
            state["updated_at"] = NowEpoch();
        }));
        NIGHTCAP_TRY(config, LoadUpdateConfig(product_.ConfigFile()));
        for (const std::string& warning : config.warnings) Log("[native-updater] warning: " + warning);
        context_.config = config;
        NIGHTCAP_TRY_VOID(product_.LoadPolicy(context_));
        NIGHTCAP_TRY(plan, product_.MakePlan(context_));
        if (plan.failed) return fail(plan.message);
        if (plan.finished) {
            message_ = plan.message;
            phase_ = plan.phase;
            if (plan.run_gc) message_ += CollectGarbage({}, false);
            return {};
        }
        return RunCandidates(plan);
    }

    Result<void> WriteState(const std::function<void(nlohmann::json&)>& change) {
        return UpdateState(state_path_, change);
    }

    void RaiseLatestDownloaded(const PayloadSummary& summary) {
        (void)UpdateState(state_path_, [&](nlohmann::json& state) {
            const auto existing = state.contains("latest_downloaded")
                                      ? PayloadSummary::FromJson(state["latest_downloaded"])
                                      : std::nullopt;
            if (!existing || product_.Compare(summary.version_name, existing->version_name) > 0) {
                state["latest_downloaded"] = summary.ToJson();
            }
        });
    }

    Result<StagedPayload> Acquire(const Candidate& candidate) {
        const Path archive = product_.ArchivePath(context_, candidate);
        const auto remove_archive = [&] {
            (void)unlink(archive.c_str());
            (void)unlink((archive.string() + ".part").c_str());
            (void)unlink((archive.string() + ".part.json").c_str());
            (void)unlink((archive.string() + ".lock").c_str());
            (void)rmdir(archive.parent_path().c_str());
        };
        if (HasZipSignature(archive)) {
            const auto started = std::chrono::steady_clock::now();
            auto staged = product_.Unpack(context_, candidate, archive);
            Trace("stage", Millis(started));
            if (staged) {
                remove_archive();
                return staged;
            }
            remove_archive();
        }
        auto started = std::chrono::steady_clock::now();
        NIGHTCAP_TRY_VOID(product_.Download(context_, candidate, archive));
        Trace("download-and-verify", Millis(started));
        started = std::chrono::steady_clock::now();
        auto staged = product_.Unpack(context_, candidate, archive);
        Trace("stage", Millis(started));
        remove_archive();
        return staged;
    }

    Result<void> RunCandidates(const Plan& plan) {
        std::vector<std::string> reasons;
        std::set<std::string> examined;
        const bool background = options_.startup_preflight || options_.automatic;
        for (const Candidate& candidate : plan.candidates) {
            const std::string label = Label(candidate.release.version_name, candidate.release.client_version);
            std::optional<StagedPayload> payload;
            auto found = product_.FindStaged(context_, candidate);
            if (found && found->has_value()) payload = **found;
            if (!payload) {
                SetPhase("downloading");
                progress_.Send("Downloading " + display_ + "...");
                auto acquired = Acquire(candidate);
                if (!acquired) {
                    reasons.push_back(label + " could not be prepared: " + acquired.error().message);
                    continue;
                }
                payload = std::move(*acquired);
            }
            examined.insert(payload->summary.payload_id);
            RaiseLatestDownloaded(payload->summary);
            if (background && product_.PriorRejection(context_, *payload)) {
                reasons.push_back(label + " already failed its test launch with this Nightcap");
                continue;
            }
            SetPhase("verifying");
            progress_.Send("Verifying " + display_ + "...");
            const Acceptance accepted = product_.Accept(context_, *payload, candidate);
            if (accepted.kind == AcceptKind::kRejected) {
                reasons.push_back(label + " was rejected: " + accepted.reason);
                continue;
            }
            std::string approval_path;
            if (accepted.kind == AcceptKind::kNeedsCheck) {
                if (options_.skip_canary) {
                    reasons.push_back(label + " could not be prepared: an unlisted " + display_ +
                                      " build cannot become current without its test launches");
                    continue;
                }
                std::vector<CheckResult> results;
                bool proved = true;
                for (int run = 1; run <= 2 && proved; ++run) {
                    progress_.Send("Testing latest " + display_ + " (" + std::to_string(run) + "/2)...");
                    CheckResult result = product_.ReadinessCheck(context_, *payload, run);
                    Trace("canary[" + std::to_string(run) + "/2]", result.elapsed.count());
                    if (result.kind == CheckKind::kPass) {
                        results.push_back(std::move(result));
                    } else if (result.kind == CheckKind::kRetryLater) {
                        reasons.push_back(label + " could not be prepared: " + result.reason);
                        proved = false;
                    } else {
                        product_.RecordRejection(context_, *payload, result.reason);
                        std::string reason = label + " was rejected: " + result.reason;
                        if (!result.log_path.empty()) reason += "; log: " + result.log_path.string();
                        reasons.push_back(std::move(reason));
                        proved = false;
                    }
                }
                if (!proved) continue;
                auto recorded = product_.RecordPass(context_, *payload, results);
                if (!recorded) {
                    reasons.push_back(label + " could not be prepared: " + recorded.error().message);
                    continue;
                }
                approval_path = std::move(*recorded);
            }
            auto manifest = product_.ManifestFor(context_, *payload, approval_path);
            if (!manifest) {
                reasons.push_back(label + " could not be prepared: " + manifest.error().message);
                continue;
            }
            progress_.Send("Installing " + display_ + "...");
            if (auto installed = product_.Install(context_, *payload); !installed) {
                reasons.push_back(label + " could not be installed: " + installed.error().message);
                continue;
            }
            const auto started = std::chrono::steady_clock::now();
            auto activated = store_.Activate(
                *manifest, [&] { return product_.VerifyForActivation(context_, *payload, approval_path); });
            Trace("promote", Millis(started));
            if (!activated && product_.InstallsOutsideStore()) {
                Log("[native-updater] warning: " + label +
                    " is installed but not recorded: " + activated.error().message);
                message_ = "installed " + label;
                installed_version_ = candidate.release.version_name;
                phase_ = "current";
                return {};
            }
            if (!activated) {
                reasons.push_back(label + " could not be prepared: " + activated.error().message);
                continue;
            }
            installed_version_ = candidate.release.version_name;
            message_ = candidate.listed ? "installed " + label : label + " passed two test launches and is current";
            for (std::size_t i = 0; i < reasons.size(); ++i) message_ += (i == 0 ? "; " : ", ") + reasons[i];
            message_ += CollectGarbage(examined, true);
            phase_ = "current";
            return {};
        }
        const std::string last = reasons.empty() ? "no candidate could be installed" : reasons.back();
        if (!plan.current) return fail("no " + display_ + " payload could be installed; " + last);
        phase_ = product_.StaleBlocks() ? "blocked" : "current";
        message_ = "kept " + Label(plan.current->version_name, plan.current->client_version) + "; " + last;
        if (product_.StaleBlocks() && plan.latest &&
            product_.Compare(plan.latest->version_name, plan.current->version_name) > 0) {
            message_ += "; " + display_ + " " + plan.latest->version_name +
                        " is published, so this session can be rejected as outdated";
        }
        return {};
    }

    std::string CollectGarbage(const std::set<std::string>& examined, bool activated) {
        if (KeepOldPayloads()) return {};
        auto pair = store_.ReadPair();
        if (!pair) {
            Log("[native-updater] warning: skipped cleanup: " + pair.error().message);
            return {};
        }
        GcPlan gc;
        const auto keep = [&](const std::optional<nlohmann::json>& manifest) {
            if (manifest && manifest->contains("payload_id") && (*manifest)["payload_id"].is_string()) {
                gc.keep_always.insert((*manifest)["payload_id"].get<std::string>());
            }
        };
        keep(pair->current);
        if (!product_.KeepsRollback()) {
            // Forget the rollback before its payload goes, so it never names a missing payload.
            product_.CollectExtras(context_);
            bool held = false;
            if (product_.InUse(context_)) {
                std::error_code ignored;
                for (const auto& entry : std::filesystem::directory_iterator(store_.payloads_dir(), ignored)) {
                    const std::string id = entry.path().filename().string();
                    if (product_.IsPayloadId(id) && gc.keep_always.insert(id).second) held = true;
                }
            }
            const std::string note =
                !held       ? std::string()
                : activated ? "; " + display_ +
                                  " is open: restart it to use this build, and the next update after "
                                  "it closes removes the old one"
                            : "; " + display_ + " is open, so its older build stays until an update after it closes";
            auto report = store_.CollectGarbage(gc);
            if (!report) {
                Log("[native-updater] warning: cleanup failed: " + report.error().message);
                return note;
            }
            if (report->freed_bytes == 0 && report->removed_payloads == 0) return note;
            return "; freed " + std::to_string(report->freed_bytes / kMiB) + " MiB from " +
                   std::to_string(report->removed_payloads) + " older payload(s)" + note;
        }
        keep(pair->previous_good);
        const nlohmann::json state = LoadStateOrEmpty(state_path_);
        for (const char* key : {"latest_downloaded", "held_back"}) {
            if (state.contains(key)) {
                if (const auto summary = PayloadSummary::FromJson(state[key]))
                    gc.keep_always.insert(summary->payload_id);
            }
        }
        for (const std::string& id : examined) {
            if (gc.keep_always.count(id) == 0) gc.keep_if_room.insert(id);
        }
        auto report = store_.CollectGarbage(gc);
        if (!report) {
            Log("[native-updater] warning: cleanup failed: " + report.error().message);
            return {};
        }
        product_.CollectExtras(context_);
        if (report->freed_bytes == 0 && report->removed_payloads == 0) return {};
        return "; freed " + std::to_string(report->freed_bytes / kMiB) + " MiB from " +
               std::to_string(report->removed_payloads) + " superseded payload(s)";
    }

    Product& product_;
    RunOptions options_;
    Progress progress_;
    std::string display_;
    Store store_;
    RunContext context_;
    Path state_path_;
    std::string message_;
    std::string phase_ = "current";
    std::string installed_version_;
};

}  // namespace

RunOutcome RunUpdate(Product& product, const RunOptions& options, const RunServices& services) {
    Runner runner(product, options, services);
    return runner.Run();
}

}  // namespace nightcap::update
