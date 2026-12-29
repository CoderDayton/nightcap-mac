// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/roblox/provider.h"

#include <unistd.h>

#include <algorithm>

#include "update/io/atomic_file.h"
#include "update/net/downloader.h"
#include "update/roblox/unpack.h"
#include "update/core/state_file.h"

namespace nightcap::update {
namespace {

constexpr char kDiscoveryPrefix[] = "https://clientsettingscdn.roblox.com/v2/client-version/";
constexpr std::uint64_t kMaxDownloadBytes = 1024 * kMiB;
constexpr std::chrono::seconds kHiddenLaunchTimeout{60};

bool ValidVersionText(std::string_view version) {
    if (version.empty() || version.size() > 64 || version.front() == '.' || version.back() == '.') return false;
    bool previous_dot = false;
    for (const char c : version) {
        if (c == '.') {
            if (previous_dot) return false;
            previous_dot = true;
        } else if (c >= '0' && c <= '9') {
            previous_dot = false;
        } else {
            return false;
        }
    }
    return true;
}

std::string JsonString(const nlohmann::json& object, const char* key) {
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

std::string Label(const std::string& version, const std::string& client_version) {
    return "Roblox " + version + " (" + client_version + ")";
}

void RecordLatest(const Path& state_path, const ReleaseInfo& discovered) {
    (void)UpdateState(state_path, [&](nlohmann::json& state) {
        state["metadata_status"] = "available";
        state["checked_at"] = NowEpoch();
        const std::string seen = state.contains("latest_seen") && state["latest_seen"].is_object()
                                     ? JsonString(state["latest_seen"], "version_name")
                                     : std::string();
        if (seen.empty() || CompareVersionNames(discovered.version_name, seen) > 0) {
            state["latest_seen"] = {
                {"version_name", discovered.version_name}, {"client_version", discovered.client_version}};
        }
    });
}

}  // namespace

Result<ReleaseInfo> ParseDiscoveryResponse(std::string_view body, const ClientKind& kind) {
    nlohmann::json json = nlohmann::json::parse(body.begin(), body.end(), nullptr, false);
    if (!json.is_object()) return fail("Roblox returned no usable client version");
    const auto version = json.find("version");
    const auto upload = json.find("clientVersionUpload");
    if (version == json.end() || !version->is_string() || upload == json.end() || !upload->is_string() ||
        !ValidVersionText(version->get<std::string>()) || !IsClientVersion(upload->get<std::string>())) {
        return fail("Roblox returned no usable client version");
    }
    return ReleaseFor(version->get<std::string>(), upload->get<std::string>(), kind);
}

ReleaseInfo ReleaseFor(const std::string& version_name, const std::string& client_version, const ClientKind& kind) {
    ReleaseInfo release;
    release.version_name = version_name;
    release.client_version = client_version;
    release.url = "https://setup.rbxcdn.com/mac/" + client_version + "-" + std::string(kind.archive);
    release.allowed_hosts = {"setup.rbxcdn.com"};
    release.max_bytes = kMaxDownloadBytes;
    return release;
}

Result<ReleaseInfo> DiscoverRelease(const ClientKind& kind) {
    DownloadRequest request;
    request.url = kDiscoveryPrefix + std::string(kind.channel);
    request.allowed_hosts = {"clientsettingscdn.roblox.com"};
    request.max_bytes = 64 * 1024;
    request.connect_timeout = std::chrono::seconds(5);
    request.total_timeout = std::chrono::seconds(15);
    request.attempts = 2;
    request.accept = "application/json";
    NIGHTCAP_TRY(body, DownloadToMemory(request));
    return ParseDiscoveryResponse(body, kind);
}

Result<void> DownloadRelease(RunContext& context, const Candidate& candidate, const Path& destination,
                             const std::string& label) {
    DownloadRequest request;
    request.url = candidate.release.url;
    request.allowed_hosts = candidate.release.allowed_hosts;
    request.max_bytes = candidate.release.max_bytes;
    request.expected_size = candidate.release.expected_size;
    request.expected_sha256 = candidate.release.expected_sha256;
    request.connect_timeout = std::chrono::seconds(10);
    request.attempts = 3;
    Progress* progress = context.progress;
    request.on_progress = [progress, label](std::uint64_t received, std::uint64_t total) {
        if (progress != nullptr) progress->Download(label, received, total);
    };
    request.on_retry = [progress, label] {
        if (progress != nullptr) progress->Send("Retrying " + label + " download...");
    };
    return DownloadToFile(request, destination);
}

Result<std::uint64_t> MeasureRelease(const ReleaseInfo& release) {
    DownloadRequest request;
    request.url = release.url;
    request.allowed_hosts = release.allowed_hosts;
    request.connect_timeout = std::chrono::seconds(5);
    request.total_timeout = std::chrono::seconds(10);
    return DownloadSize(request);
}

Assessment AssessStore(const Store& store, const AssessRequest& request) {
    Assessment result;
    result.installed = request.installed;
    const Path state_path = store.root() / "update.json";
    std::string newest_client;
    if (request.online) {
        if (auto discovered = request.discover()) {
            // An update holding the store writes update.json too; only write it when nothing else does.
            if (const auto lock = store.Lock()) RecordLatest(state_path, *discovered);
            result.newest = discovered->version_name;
            newest_client = discovered->client_version;
        } else {
            result.stale = true;
            Log("[native-updater] warning: update metadata is temporarily unavailable: " + discovered.error().message);
        }
    }
    if (result.newest.empty()) {
        const nlohmann::json state = LoadStateOrEmpty(state_path);
        if (const auto seen = state.find("latest_seen"); seen != state.end() && seen->is_object()) {
            result.newest = JsonString(*seen, "version_name");
            newest_client = JsonString(*seen, "client_version");
        }
    }
    result.state = AssessRoblox(result.installed, result.newest, request.required_after.value_or(0));
    if (!request.required_after && result.state == RobloxState::kRequired) result.state = RobloxState::kAvailable;
    if (request.online && !result.stale && result.state == RobloxState::kMissing && !newest_client.empty()) {
        if (auto size = request.measure(ReleaseFor(result.newest, newest_client, *request.kind))) {
            result.download_size = *size;
        }
    }
    return result;
}

RobloxProduct::RobloxProduct(RobloxEnvironment environment) : env_(std::move(environment)) {
    if (!env_.discover) {
        env_.discover = [] { return DiscoverRelease(kPlayerClient); };
    }
    if (!env_.download) {
        env_.download = [](RunContext& context, const Candidate& candidate, const Path& destination) {
            return DownloadRelease(context, candidate, destination, "Roblox");
        };
    }
    if (!env_.measure) env_.measure = MeasureRelease;
}

Store RobloxProduct::OpenStore(std::chrono::milliseconds lock_wait, std::function<void()> on_busy) const {
    return Store(
        env_.data_root, [](std::string_view id) { return IsRobloxPayloadId(id); }, lock_wait, std::move(on_busy));
}

Result<void> RobloxProduct::LoadPolicy(RunContext&) { return LoadCatalogNow(); }

Result<void> RobloxProduct::LoadCatalogNow() {
    NIGHTCAP_TRY(catalog, LoadCatalog(env_.catalog_path));
    catalog_ = std::move(catalog);
    return {};
}

Result<ReleaseInfo> RobloxProduct::CheckLatest() { return env_.discover(); }

Result<RobloxProduct::Inspection> RobloxProduct::Inspect(const Store& store) {
    Inspection result;
    // An unreadable record leaves nothing runnable, so the next build replaces it.
    const Result<std::optional<nlohmann::json>> read = store.ReadManifest(store.current_path());
    if (!read) {
        result.problem = read.error().message;
        return result;
    }
    const std::optional<nlohmann::json>& manifest = *read;
    if (!manifest) {
        result.problem = "no payload is installed";
        return result;
    }
    result.manifest = *manifest;
    const std::string id = JsonString(*manifest, "payload_id");
    if (!IsRobloxPayloadId(id)) {
        result.problem = store.current_path().string() + " names the unsupported payload id " + id;
        return result;
    }
    const Path directory = store.payload_dir(id);
    if (auto layout = CheckLayout(directory); !layout) {
        result.problem = layout.error().message;
        return result;
    }
    auto metadata = ReadPayloadMetadata(directory);
    if (!metadata) {
        result.problem = metadata.error().message;
        return result;
    }
    if (metadata->payload_id() != id || JsonString(*manifest, "version_name") != metadata->version_name ||
        JsonString(*manifest, "client_version") != metadata->client_version ||
        JsonString(*manifest, "macho_uuid") != metadata->macho_uuid) {
        result.problem = store.current_path().string() + " does not match the metadata of " + id;
        return result;
    }
    if (manifest->contains("payload_sha256") &&
        JsonString(*manifest, "payload_sha256") != metadata->executable_sha256) {
        result.problem = store.current_path().string() + ": payload_sha256 does not match the payload";
        return result;
    }
    result.metadata = *metadata;
    result.installed = PayloadSummary{id, metadata->version_name, metadata->client_version};
    if (auto executable = VerifyExecutable(directory, *metadata, DigestCache()); !executable) {
        result.problem = executable.error().message;
        return result;
    }
    result.runnable = true;
    if (!manifest->contains("payload_sha256")) {
        nlohmann::json filled = *manifest;
        filled["payload_sha256"] = metadata->executable_sha256;
        (void)store.WriteCurrentOnly(*manifest, filled);
    }
    return result;
}

Result<PayloadSummary> RobloxProduct::VerifyCurrent(const Store& store) {
    NIGHTCAP_TRY_VOID(LoadCatalogNow());
    NIGHTCAP_TRY(current, store.ReadCurrent());
    if (!current) return fail("no payload is installed");
    NIGHTCAP_TRY(inspection, Inspect(store));
    if (!inspection.runnable) return fail(inspection.problem);
    return *inspection.installed;
}

Result<nlohmann::json> RobloxProduct::Status(const Store& store) {
    NIGHTCAP_TRY(current, store.ReadCurrent());
    nlohmann::json status;
    auto updates = ReadJsonIfExists(store.root() / "update.json", kStateFileLimit);
    status["updates"] = updates && updates->has_value() ? **updates : nlohmann::json(nullptr);
    status["current"] = current ? *current : nlohmann::json(nullptr);
    return status;
}

Result<Assessment> RobloxProduct::Assess(const Store& store, bool online) {
    NIGHTCAP_TRY_VOID(LoadCatalogNow());
    NIGHTCAP_TRY(inspected, Inspect(store));
    return AssessStore(store, {.installed = inspected.runnable ? inspected.installed->version_name : std::string(),
                               .online = online,
                               .required_after = catalog_.required_after,
                               .kind = &kPlayerClient,
                               .discover = env_.discover,
                               .measure = env_.measure});
}

Result<Path> RobloxProduct::PrepareClient(const Path& output, const Path& zip, const std::string& client_version) {
    NIGHTCAP_TRY_VOID(LoadCatalogNow());
    const CatalogProfile* profile = catalog_.FindClient(client_version);
    if (profile == nullptr) return fail("the client version is not exact-supported");
    std::error_code error;
    if (std::filesystem::exists(output, error) && !std::filesystem::is_empty(output, error)) {
        return fail(output.string() + " is not empty");
    }
    const Path target = output / "prepared";
    NIGHTCAP_TRY_VOID(MakeDirectories(target, 0755));
    UnpackRequest request;
    request.archive = zip;
    request.target_dir = target;
    request.expected_version_name = profile->version_name;
    request.client_version = profile->client_version;
    request.expected_uuid = profile->macho_uuid;
    request.expected_executable_sha256 = profile->executable_sha256;
    request.source = "native-local-import";
    request.listed = true;
    auto unpacked = UnpackClientArchive(request);
    if (!unpacked) {
        (void)RemoveTreeWritable(target);
        return fail(unpacked.error().message);
    }
    return target;
}

Result<Plan> RobloxProduct::MakePlan(RunContext& context) {
    const RunOptions& options = context.options;
    const Store& store = *context.store;
    const Path& state_path = context.state_path;
    Plan plan;
    const bool background = options.startup_preflight || options.automatic;
    NIGHTCAP_TRY(inspected, Inspect(store));
    if (inspected.runnable) plan.current = inspected.installed;

    if (!context.config.automatic && background) {
        (void)UpdateState(state_path, [](nlohmann::json& state) { state["phase"] = "disabled"; });
        plan.phase = "disabled";
        if (inspected.runnable) {
            plan.finished = true;
            plan.message = "automatic Roblox updates are disabled";
            return plan;
        }
        plan.failed = true;
        plan.message = "no runnable payload is installed and automatic updates are disabled";
        return plan;
    }

    std::optional<ReleaseInfo> latest;
    if (!(options.no_latest_check || options.startup_preflight)) {
        const auto started = std::chrono::steady_clock::now();
        auto discovered = env_.discover();
        if (TraceEnabled()) {
            Log("  [update] check-latest " +
                std::to_string(
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started)
                        .count()) +
                " ms");
        }
        if (discovered) {
            latest = *discovered;
            RecordLatest(state_path, *discovered);
        } else {
            (void)UpdateState(state_path, [](nlohmann::json& state) { state["metadata_status"] = "unavailable"; });
            Log("[native-updater] warning: update metadata is temporarily unavailable: " + discovered.error().message);
        }
    } else if (options.startup_preflight) {
        (void)UpdateState(state_path, [](nlohmann::json& state) { state["metadata_status"] = "deferred"; });
    }

    nlohmann::json state = LoadStateOrEmpty(state_path);
    if (state.contains("held_back")) {
        (void)UpdateState(state_path, [](nlohmann::json& value) { value.erase("held_back"); });
    }
    if (state.contains("latest_downloaded")) {
        if (const auto downloaded = PayloadSummary::FromJson(state["latest_downloaded"])) {
            const Path directory = store.payload_dir(downloaded->payload_id);
            auto metadata = IsRobloxPayloadId(downloaded->payload_id) ? ReadPayloadMetadata(directory)
                                                                      : Result<PayloadMetadata>(fail("bad id"));
            const bool staged = metadata && CheckLayout(directory) &&
                                metadata->payload_id() == downloaded->payload_id &&
                                metadata->version_name == downloaded->version_name;
            if (staged && (!latest || CompareVersionNames(downloaded->version_name, latest->version_name) > 0)) {
                latest = ReleaseFor(downloaded->version_name, downloaded->client_version);
            }
        }
    }
    plan.latest = latest;

    const bool latest_newer =
        latest && (!plan.current || CompareVersionNames(latest->version_name, plan.current->version_name) > 0);
    if (plan.current && !latest_newer) {
        plan.finished = true;
        plan.message = "Roblox " + plan.current->version_name + " is installed";
        plan.run_gc = true;
        return plan;
    }

    if (latest_newer) {
        Candidate candidate;
        candidate.release = *latest;
        const CatalogProfile* profile = catalog_.Find(latest->version_name, latest->client_version);
        candidate.listed = profile != nullptr;
        plan.candidates.push_back(std::move(candidate));
    }
    if (plan.candidates.empty()) {
        if (!plan.current) {
            plan.failed = true;
            plan.message = "no Roblox payload is available to install";
        } else {
            plan.finished = true;
            plan.message =
                "installed " + Label(plan.current->version_name, plan.current->client_version) + " remains installed";
        }
    }
    return plan;
}

Result<std::optional<StagedPayload>> RobloxProduct::FindStaged(RunContext& context, const Candidate& candidate) {
    const Store& store = *context.store;
    std::vector<StagedPayload> matches;
    std::error_code error;
    const std::string prefix = candidate.release.client_version + "-";
    for (std::filesystem::directory_iterator it(store.payloads_dir(), error), end; !error && it != end;
         it.increment(error)) {
        const std::string name = it->path().filename().string();
        if (!IsRobloxPayloadId(name) || name.rfind(prefix, 0) != 0) continue;
        if (!CheckLayout(it->path())) continue;
        auto metadata = ReadPayloadMetadata(it->path());
        if (!metadata || metadata->payload_id() != name || metadata->version_name != candidate.release.version_name)
            continue;
        if (candidate.listed) {
            const CatalogProfile* profile =
                catalog_.Find(candidate.release.version_name, candidate.release.client_version);
            if (profile == nullptr || profile->macho_uuid != metadata->macho_uuid) continue;
        }
        matches.push_back({PayloadSummary{name, metadata->version_name, metadata->client_version}, it->path()});
    }
    if (matches.size() != 1) return std::optional<StagedPayload>();
    return std::optional<StagedPayload>(std::move(matches.front()));
}

Path RobloxProduct::ArchivePath(RunContext& context, const Candidate& candidate) {
    const std::string& cv = candidate.release.client_version;
    return context.cache_dir / "archives" / cv / (cv + "-RobloxPlayer.zip");
}

Result<void> RobloxProduct::Download(RunContext& context, const Candidate& candidate, const Path& destination) {
    return env_.download(context, candidate, destination);
}

Result<StagedPayload> RobloxProduct::Unpack(RunContext& context, const Candidate& candidate, const Path& archive) {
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
    request.listed = candidate.listed;
    if (candidate.listed) {
        if (const CatalogProfile* profile =
                catalog_.Find(candidate.release.version_name, candidate.release.client_version)) {
            request.expected_uuid = profile->macho_uuid;
            request.expected_executable_sha256 = profile->executable_sha256;
        }
    }
    NIGHTCAP_TRY(metadata, UnpackClientArchive(request));
    const std::string id = metadata.payload_id();
    if (!IsRobloxPayloadId(id)) return fail("downloaded Roblox produced an invalid payload id " + id);
    auto outcome = store.Publish(stage, id, [&](const Path& existing) {
        auto recorded = ReadPayloadMetadata(existing);
        return recorded && recorded->executable_sha256 == metadata.executable_sha256 &&
               recorded->tree_sha256 == metadata.tree_sha256 && recorded->file_count == metadata.file_count &&
               VerifyPayloadFull(existing, *recorded);
    });
    if (!outcome) return fail(outcome.error().message);
    verified_[id] = VerifiedTree{metadata.executable_sha256, metadata.tree_sha256, metadata.file_count};
    return StagedPayload{PayloadSummary{id, metadata.version_name, metadata.client_version}, store.payload_dir(id)};
}

Acceptance RobloxProduct::Accept(RunContext&, const StagedPayload& staged, const Candidate& candidate) {
    Acceptance acceptance;
    auto metadata = ReadPayloadMetadata(staged.directory);
    if (!metadata) {
        acceptance.reason = metadata.error().message;
        return acceptance;
    }
    const CatalogProfile* profile = catalog_.Find(candidate.release.version_name, candidate.release.client_version);
    if (profile != nullptr && profile->macho_uuid != metadata->macho_uuid) {
        acceptance.reason = "its LC_UUID differs from the catalog's build";
        return acceptance;
    }
    if (profile != nullptr && profile->executable_sha256 != metadata->executable_sha256) {
        acceptance.reason = "its executable differs from the catalog's build";
        return acceptance;
    }
    acceptance.kind = profile != nullptr ? AcceptKind::kListed : AcceptKind::kNeedsCheck;
    return acceptance;
}

CanaryConfig RobloxProduct::CanarySettings() const {
    CanaryConfig config;
    config.launcher = env_.canary_launcher;
    config.system_root = env_.system_root;
    config.cache_root = env_.cache_root;
    config.state_root = env_.state_root;
    config.runner = env_.canary_runner;
    config.environment = env_.environment;
    return config;
}

CheckResult RobloxProduct::ReadinessCheck(RunContext&, const StagedPayload& staged, int) {
    const Path executable = ExecutablePath(staged.directory);
    CanaryConfig config = CanarySettings();
    CanaryOutcome outcome;
    if (hidden_launches_) {
        CanaryConfig hidden = config;
        hidden.hidden = true;
        hidden.timeout = kHiddenLaunchTimeout;
        outcome = RunReadinessLaunch(hidden, executable);
        // A desktop or driver that can't draw a window it never shows would fail a good build.
        hidden_launches_ = outcome.kind != CanaryKind::kFail;
        if (!hidden_launches_)
            Log("[native-updater] the hidden test launch failed, trying with a window: " + outcome.reason);
    }
    if (!hidden_launches_) outcome = RunReadinessLaunch(config, executable);
    CheckResult result;
    result.kind = outcome.kind == CanaryKind::kPass         ? CheckKind::kPass
                  : outcome.kind == CanaryKind::kRetryLater ? CheckKind::kRetryLater
                                                            : CheckKind::kFail;
    result.reason = outcome.reason;
    result.log_path = outcome.log_path;
    result.log_sha256 = outcome.log_sha256;
    result.elapsed = outcome.elapsed;
    return result;
}

Result<nlohmann::json> RobloxProduct::ManifestFor(RunContext&, const StagedPayload& staged) {
    NIGHTCAP_TRY(metadata, ReadPayloadMetadata(staged.directory));
    nlohmann::json manifest = {
        {"schema_version", 1},
        {"payload_id", staged.summary.payload_id},
        {"payload_path", "payloads/" + staged.summary.payload_id},
        {"version_name", metadata.version_name},
        {"client_version", metadata.client_version},
        {"macho_uuid", metadata.macho_uuid},
        {"payload_sha256", metadata.executable_sha256},
        {"activated_at_epoch", NowEpoch()},
    };
    return manifest;
}

Result<void> RobloxProduct::VerifyForActivation(RunContext&, const StagedPayload& staged) {
    NIGHTCAP_TRY_VOID(CheckLayout(staged.directory));
    NIGHTCAP_TRY(metadata, ReadPayloadMetadata(staged.directory));
    const auto known = verified_.find(staged.summary.payload_id);
    const bool trusted = known != verified_.end() && known->second.executable_sha256 == metadata.executable_sha256 &&
                         known->second.tree_sha256 == metadata.tree_sha256 &&
                         known->second.file_count == metadata.file_count;
    if (!trusted) NIGHTCAP_TRY_VOID(VerifyPayloadFull(staged.directory, metadata));
    return {};
}

std::optional<PayloadSummary> RobloxProduct::ActiveSummary(RunContext& context) {
    auto manifest = ReadJsonIfExists(context.store->current_path(), kManifestLimit);
    if (!manifest || !manifest->has_value()) return std::nullopt;
    return PayloadSummary::FromJson(**manifest);
}

bool RobloxProduct::IsStale(const std::optional<PayloadSummary>& active, const nlohmann::json& state) {
    if (!active) return false;
    if (state.contains("latest_seen") && state["latest_seen"].is_object()) {
        const std::string seen = JsonString(state["latest_seen"], "version_name");
        if (!seen.empty() && CompareVersionNames(seen, active->version_name) > 0) return true;
    }
    return false;
}

namespace {

void RemoveMatching(const Path& directory, std::string_view prefix, CleanupTally* tally) {
    std::error_code error;
    std::vector<Path> doomed;
    for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error)) {
        if (it->path().filename().string().rfind(prefix, 0) == 0) doomed.push_back(it->path());
    }
    for (const Path& path : doomed) {
        std::uint64_t bytes = 0;
        if (RemoveTreeWritable(path, &bytes)) {
            ++tally->count;
            tally->bytes += bytes;
        }
    }
}

}  // namespace

CleanupTally RobloxProduct::CleanStale(RunContext&) {
    CleanupTally tally;
    // Approvals and rejections were how older versions kept a build from being installed.
    for (const char* retired : {"approvals", "rejections"}) {
        std::uint64_t bytes = 0;
        std::error_code error;
        if (std::filesystem::exists(env_.data_root / retired, error) &&
            RemoveTreeWritable(env_.data_root / retired, &bytes)) {
            ++tally.count;
            tally.bytes += bytes;
        }
    }
    RemoveMatching(env_.cache_root / "update", "canary-", &tally);
    RemoveMatching(env_.cache_root / "downloads" / "native-updater", ".update-", &tally);
    RemoveMatching(env_.cache_root / "downloads" / "native-updater", ".native-update-canary-", &tally);
    RemoveMatching(env_.cache_root, ".native-update-canary-", &tally);
    return tally;
}

void RobloxProduct::CollectExtras(RunContext&) { PruneCanaryLogs(env_.state_root, 10); }

}  // namespace nightcap::update
