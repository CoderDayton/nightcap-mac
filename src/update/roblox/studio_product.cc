// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/roblox/studio_product.h"

#include <unistd.h>

#include "update/core/state_file.h"
#include "update/roblox/catalog.h"
#include "update/roblox/unpack.h"

namespace nightcap::update {
namespace {

std::string JsonText(const nlohmann::json& object, const char* key) {
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

bool Replaces(const ReleaseInfo& latest, const std::optional<PayloadSummary>& current) {
    return !current || CompareVersionNames(latest.version_name, current->version_name) != 0;
}

}  // namespace

StudioProduct::StudioProduct(StudioEnvironment environment) : env_(std::move(environment)) {
    if (!env_.discover) env_.discover = [] { return DiscoverRelease(kStudioClient); };
    if (!env_.download) {
        env_.download = [](RunContext& context, const Candidate& candidate, const Path& destination) {
            return DownloadRelease(context, candidate, destination, std::string(kStudioClient.display));
        };
    }
    if (!env_.measure) env_.measure = MeasureRelease;
}

bool StudioProduct::IsPayloadId(std::string_view id) const { return IsRobloxPayloadId(id); }

int StudioProduct::Compare(std::string_view a, std::string_view b) const { return CompareVersionNames(a, b); }

Store StudioProduct::OpenStore(std::chrono::milliseconds lock_wait, std::function<void()> on_busy) const {
    return Store(
        env_.data_root, [](std::string_view id) { return IsRobloxPayloadId(id); }, lock_wait, std::move(on_busy));
}

Result<PayloadSummary> StudioProduct::VerifyCurrent(const Store& store) const {
    NIGHTCAP_TRY(manifest, store.ReadManifest(store.current_path()));
    if (!manifest) return fail("Roblox Studio is not installed");
    const std::string id = JsonText(*manifest, "payload_id");
    if (!IsRobloxPayloadId(id)) return fail(store.current_path().string() + " names the unsupported payload id " + id);
    const Path directory = store.payload_dir(id);
    NIGHTCAP_TRY_VOID(CheckLayout(directory, kStudioClient));
    NIGHTCAP_TRY(metadata, ReadPayloadMetadata(directory, kStudioClient));
    if (metadata.payload_id() != id || JsonText(*manifest, "version_name") != metadata.version_name ||
        JsonText(*manifest, "client_version") != metadata.client_version ||
        JsonText(*manifest, "macho_uuid") != metadata.macho_uuid ||
        JsonText(*manifest, "payload_sha256") != metadata.executable_sha256) {
        return fail(store.current_path().string() + " does not match the metadata of " + id);
    }
    if (env_.digest_cache.empty()) {
        NIGHTCAP_TRY(digest, Sha256File(ExecutablePath(directory, kStudioClient)));
        if (digest != metadata.executable_sha256) {
            return fail(ExecutablePath(directory, kStudioClient).string() + ": executable hash mismatch");
        }
    } else {
        NIGHTCAP_TRY_VOID(VerifyExecutable(directory, metadata, env_.digest_cache, kStudioClient));
    }
    return PayloadSummary{id, metadata.version_name, metadata.client_version};
}

Assessment StudioProduct::Assess(const Store& store, bool online) const {
    const auto installed = VerifyCurrent(store);
    return AssessStore(store, {.installed = installed ? installed->version_name : std::string(),
                               .online = online,
                               .required_after = std::nullopt,
                               .kind = &kStudioClient,
                               .discover = env_.discover,
                               .measure = env_.measure});
}

Result<Plan> StudioProduct::MakePlan(RunContext& context) {
    Plan plan;
    if (auto installed = VerifyCurrent(*context.store)) plan.current = *installed;
    if (context.options.startup_preflight || (context.options.automatic && !context.config.automatic)) {
        plan.finished = true;
        plan.message = context.options.startup_preflight ? "starting Roblox Studio never updates it"
                                                         : "automatic Roblox updates are disabled";
        return plan;
    }
    if (!context.options.no_latest_check) {
        auto discovered = env_.discover();
        if (discovered) {
            plan.latest = *discovered;
            (void)UpdateState(context.state_path, [&](nlohmann::json& state) {
                state["checked_at"] = NowEpoch();
                state["latest_seen"] = {
                    {"version_name", discovered->version_name}, {"client_version", discovered->client_version}};
            });
        } else {
            Log("[native-updater] warning: cannot ask Roblox for the newest Studio: " + discovered.error().message);
        }
    }
    if (plan.latest && Replaces(*plan.latest, plan.current)) {
        plan.candidates.push_back(Candidate{*plan.latest, true});
        return plan;
    }
    if (plan.current) {
        plan.finished = true;
        plan.message = "Roblox Studio " + plan.current->version_name + " is installed";
        plan.run_gc = true;
        return plan;
    }
    plan.failed = true;
    plan.message = "Roblox Studio is not installed and Roblox did not say which build is newest";
    return plan;
}

Result<std::optional<StagedPayload>> StudioProduct::FindStaged(RunContext& context, const Candidate& candidate) {
    std::vector<StagedPayload> matches;
    std::error_code error;
    const std::string prefix = candidate.release.client_version + "-";
    for (std::filesystem::directory_iterator it(context.store->payloads_dir(), error), end; !error && it != end;
         it.increment(error)) {
        const std::string name = it->path().filename().string();
        if (!IsRobloxPayloadId(name) || !name.starts_with(prefix)) continue;
        if (!CheckLayout(it->path(), kStudioClient)) continue;
        auto metadata = ReadPayloadMetadata(it->path(), kStudioClient);
        if (!metadata || metadata->payload_id() != name || metadata->version_name != candidate.release.version_name)
            continue;
        if (auto intact = VerifyPayloadFull(it->path(), *metadata, kStudioClient); !intact) {
            Log("[native-updater] warning: downloading Roblox Studio again: " + intact.error().message);
            continue;
        }
        matches.push_back({PayloadSummary{name, metadata->version_name, metadata->client_version}, it->path()});
    }
    if (matches.size() != 1) return std::optional<StagedPayload>();
    return std::optional<StagedPayload>(std::move(matches.front()));
}

Path StudioProduct::ArchivePath(RunContext& context, const Candidate& candidate) {
    const std::string& client_version = candidate.release.client_version;
    return context.cache_dir / "archives" / client_version /
           (client_version + "-" + std::string(kStudioClient.archive));
}

Result<void> StudioProduct::Download(RunContext& context, const Candidate& candidate, const Path& destination) {
    return env_.download(context, candidate, destination);
}

Result<StagedPayload> StudioProduct::Unpack(RunContext& context, const Candidate& candidate, const Path& archive) {
    const Store& store = *context.store;
    NIGHTCAP_TRY(stage, store.CreateStage(candidate.release.client_version));
    struct Guard {
        const Path& stage;
        ~Guard() {
            if (!Crashed()) (void)RemoveTreeWritable(stage);
        }
    } guard{stage};
    UnpackRequest request;
    request.archive = archive;
    request.target_dir = stage;
    request.expected_version_name = candidate.release.version_name;
    request.client_version = candidate.release.client_version;
    request.kind = &kStudioClient;
    NIGHTCAP_TRY(metadata, UnpackClientArchive(request));
    const std::string id = metadata.payload_id();
    if (!IsRobloxPayloadId(id)) return fail("downloaded Roblox Studio produced an invalid payload id " + id);
    auto outcome = store.Publish(stage, id, [&](const Path& existing) {
        auto recorded = ReadPayloadMetadata(existing, kStudioClient);
        return recorded && recorded->tree_sha256 == metadata.tree_sha256 &&
               VerifyPayloadFull(existing, *recorded, kStudioClient);
    });
    if (!outcome) return fail(outcome.error().message);
    verified_trees_[id] = metadata.tree_sha256;
    return StagedPayload{PayloadSummary{id, metadata.version_name, metadata.client_version}, store.payload_dir(id)};
}

Acceptance StudioProduct::Accept(RunContext&, const StagedPayload& staged, const Candidate&) {
    Acceptance acceptance;
    auto metadata = ReadPayloadMetadata(staged.directory, kStudioClient);
    if (!metadata) {
        acceptance.reason = metadata.error().message;
        return acceptance;
    }
    acceptance.kind = AcceptKind::kListed;
    return acceptance;
}

CheckResult StudioProduct::ReadinessCheck(RunContext&, const StagedPayload&, int) {
    CheckResult result;
    result.reason = "Roblox Studio has no test launch";
    return result;
}

Result<nlohmann::json> StudioProduct::ManifestFor(RunContext&, const StagedPayload& staged) {
    NIGHTCAP_TRY(metadata, ReadPayloadMetadata(staged.directory, kStudioClient));
    return nlohmann::json{
        {"schema_version", 1},
        {"payload_id", staged.summary.payload_id},
        {"payload_path", "payloads/" + staged.summary.payload_id},
        {"version_name", metadata.version_name},
        {"client_version", metadata.client_version},
        {"macho_uuid", metadata.macho_uuid},
        {"payload_sha256", metadata.executable_sha256},
        {"activated_at_epoch", NowEpoch()},
    };
}

Result<void> StudioProduct::VerifyForActivation(RunContext&, const StagedPayload& staged) {
    NIGHTCAP_TRY(metadata, ReadPayloadMetadata(staged.directory, kStudioClient));
    const auto known = verified_trees_.find(staged.summary.payload_id);
    if (known != verified_trees_.end() && known->second == metadata.tree_sha256) {
        return CheckLayout(staged.directory, kStudioClient);
    }
    return VerifyPayloadFull(staged.directory, metadata, kStudioClient);
}

std::optional<PayloadSummary> StudioProduct::ActiveSummary(RunContext& context) {
    auto manifest = ReadJsonIfExists(context.store->current_path(), kManifestLimit);
    if (!manifest || !manifest->has_value()) return std::nullopt;
    return PayloadSummary::FromJson(**manifest);
}

bool StudioProduct::IsStale(const std::optional<PayloadSummary>& active, const nlohmann::json& state) {
    if (!active || !state.contains("latest_seen") || !state["latest_seen"].is_object()) return false;
    const std::string seen = JsonText(state["latest_seen"], "version_name");
    return !seen.empty() && CompareVersionNames(seen, active->version_name) != 0;
}

}  // namespace nightcap::update
