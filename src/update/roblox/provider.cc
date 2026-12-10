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
constexpr std::chrono::hours kRejectionLifetime{6};
constexpr std::size_t kRejectionReasonLimit = 4096;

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

RobloxProduct::RobloxProduct(RobloxEnvironment environment) : env_(std::move(environment)) {
    if (!env_.discover) {
        env_.discover = [] { return DiscoverRelease(kPlayerClient); };
    }
    if (!env_.download) {
        env_.download = [](RunContext& context, const Candidate& candidate, const Path& destination) {
            return DownloadRelease(context, candidate, destination, "Roblox");
        };
    }
    if (!env_.measure) {
        env_.measure = [](const ReleaseInfo& release) -> Result<std::uint64_t> {
            DownloadRequest request;
            request.url = release.url;
            request.allowed_hosts = release.allowed_hosts;
            request.connect_timeout = std::chrono::seconds(5);
            request.total_timeout = std::chrono::seconds(10);
            return DownloadSize(request);
        };
    }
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

bool RobloxProduct::IsListed(const PayloadMetadata& metadata) const {
    const CatalogProfile* profile = catalog_.Find(metadata.version_name, metadata.client_version);
    return profile != nullptr && profile->macho_uuid == metadata.macho_uuid &&
           profile->executable_sha256 == metadata.executable_sha256;
}

std::string RobloxProduct::CanonicalExecutable(const Path& payload_dir) const {
    std::error_code error;
    const Path canonical = std::filesystem::weakly_canonical(ExecutablePath(payload_dir), error);
    return (error ? ExecutablePath(payload_dir) : canonical).string();
}

Result<RuntimeIdentity> RobloxProduct::Runtime() const {
    if (env_.runtime_identity) return *env_.runtime_identity;
    if (!runtime_identity_) {
        NIGHTCAP_TRY(identity, ReadRuntimeIdentity(env_.runtime_binary));
        runtime_identity_ = std::move(identity);
    }
    return *runtime_identity_;
}

Result<RobloxProduct::Inspection> RobloxProduct::Inspect(const Store& store) {
    Inspection result;
    NIGHTCAP_TRY(manifest, store.ReadManifest(store.current_path()));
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
    result.listed = IsListed(*metadata);
    const std::string approval = JsonString(*manifest, "approval_path");
    result.has_approval_reference = !approval.empty();
    if (auto executable = VerifyExecutable(directory, *metadata, DigestCache()); !executable) {
        result.problem = executable.error().message;
        return result;
    }
    if (!result.listed) {
        if (!result.has_approval_reference) {
            result.problem = "Roblox " + metadata->version_name + " is not in the catalog and has no approval";
            return result;
        }
        if (auto approved = ValidateApproval(env_.data_root, approval, *metadata, CanonicalExecutable(directory));
            !approved) {
            result.problem = approved.error().message;
            return result;
        }
    }
    result.runnable = true;
    if (!manifest->contains("payload_sha256")) {
        nlohmann::json filled = *manifest;
        filled["payload_sha256"] = metadata->executable_sha256;
        (void)store.WriteCurrentOnly(*manifest, filled);
    }
    return result;
}

Result<void> RobloxProduct::VerifyManifestPayload(const Store& store, const nlohmann::json& manifest) {
    const std::string id = JsonString(manifest, "payload_id");
    if (!IsRobloxPayloadId(id)) return fail("the manifest names the unsupported payload id " + id);
    const Path directory = store.payload_dir(id);
    NIGHTCAP_TRY_VOID(CheckLayout(directory));
    NIGHTCAP_TRY(metadata, ReadPayloadMetadata(directory));
    if (metadata.payload_id() != id || JsonString(manifest, "version_name") != metadata.version_name ||
        JsonString(manifest, "client_version") != metadata.client_version ||
        JsonString(manifest, "macho_uuid") != metadata.macho_uuid) {
        return fail("the manifest does not match the metadata of " + id);
    }
    NIGHTCAP_TRY_VOID(VerifyPayloadFull(directory, metadata));
    if (IsListed(metadata)) return {};
    const std::string approval = JsonString(manifest, "approval_path");
    if (approval.empty()) return fail("Roblox " + metadata.version_name + " is not in the catalog and has no approval");
    return ValidateApproval(env_.data_root, approval, metadata, CanonicalExecutable(directory));
}

Result<PayloadSummary> RobloxProduct::VerifyCurrent(const Store& store) {
    NIGHTCAP_TRY_VOID(LoadCatalogNow());
    NIGHTCAP_TRY(pair, store.ReadPair());
    if (!pair.current) return fail("no payload is installed");
    NIGHTCAP_TRY(inspection, Inspect(store));
    if (!inspection.runnable) return fail(inspection.problem);
    return *inspection.installed;
}

Result<nlohmann::json> RobloxProduct::Status(const Store& store) {
    NIGHTCAP_TRY(pair, store.ReadPair());
    nlohmann::json status;
    auto updates = ReadJsonIfExists(store.root() / "update.json", kStateFileLimit);
    status["updates"] = updates && updates->has_value() ? **updates : nlohmann::json(nullptr);
    status["current"] = pair.current ? *pair.current : nlohmann::json(nullptr);
    status["previous_good"] = pair.previous_good ? *pair.previous_good : nlohmann::json(nullptr);
    return status;
}

Result<RobloxProduct::Assessment> RobloxProduct::Assess(const Store& store, bool online) {
    NIGHTCAP_TRY_VOID(LoadCatalogNow());
    NIGHTCAP_TRY(inspected, Inspect(store));
    Assessment result;
    if (inspected.runnable) result.installed = inspected.installed->version_name;
    const Path state_path = store.root() / "update.json";
    std::string newest_client;
    if (online) {
        if (auto discovered = env_.discover()) {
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
    // A Nightcap update can name a newer supported build before anything asked Roblox.
    if (const CatalogProfile* preferred = catalog_.Preferred();
        preferred != nullptr && CompareVersionNames(preferred->version_name, result.newest) > 0) {
        result.newest = preferred->version_name;
        newest_client = preferred->client_version;
    }
    result.state = AssessRoblox(result.installed, result.newest, catalog_.required_after);
    if (!newest_client.empty() && catalog_.Find(result.newest, newest_client) == nullptr) {
        result.newest_rejected = RejectedRecently(store, newest_client);
    }
    if (online && !result.stale && result.state == RobloxState::kMissing && !newest_client.empty()) {
        if (auto size = env_.measure(ReleaseFor(result.newest, newest_client))) result.download_size = *size;
    }
    return result;
}

bool RobloxProduct::RejectedRecently(const Store& store, const std::string& client_version) const {
    // Markers are named <payload id>-<runtime>-<key>.txt, and a payload id starts with its client version.
    const std::string tail = RejectionMarker(store, "").filename().string();
    const std::string head = client_version + "-";
    std::error_code error;
    for (std::filesystem::directory_iterator it(RejectionDirectory(), error), end; !error && it != end;
         it.increment(error)) {
        const std::string name = it->path().filename().string();
        if (!name.starts_with(head) || !name.ends_with(tail)) continue;
        std::error_code time_error;
        const auto written = std::filesystem::last_write_time(it->path(), time_error);
        if (!time_error && std::filesystem::file_time_type::clock::now() - written < kRejectionLifetime) return true;
    }
    return false;
}

Result<PayloadSummary> RobloxProduct::Rollback(const Store& store) {
    NIGHTCAP_TRY_VOID(LoadCatalogNow());
    auto restored =
        store.Rollback([&](const nlohmann::json& previous) { return VerifyManifestPayload(store, previous); });
    if (!restored) return fail(restored.error().message);
    const auto& [before, now_id] = *restored;
    const Path directory = store.payload_dir(now_id);
    NIGHTCAP_TRY(metadata, ReadPayloadMetadata(directory));
    PayloadSummary summary{now_id, metadata.version_name, metadata.client_version};
    if (before && *before != now_id) {
        std::optional<PayloadSummary> held;
        if (auto old = ReadPayloadMetadata(store.payload_dir(*before)); old) {
            held = PayloadSummary{*before, old->version_name, old->client_version};
        } else {
            held = PayloadSummary{*before, std::string(), before->substr(0, std::min<std::size_t>(before->size(), 24))};
        }
        (void)UpdateState(store.root() / "update.json",
                          [&](nlohmann::json& state) { state["held_back"] = held->ToJson(); });
    }
    return summary;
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
        auto restored = Rollback(store);
        if (restored) {
            NIGHTCAP_TRY(again, Inspect(store));
            if (again.runnable) {
                plan.finished = true;
                plan.message = "automatic Roblox updates are disabled; using the installed Roblox " +
                               restored->version_name + " this version supports";
                return plan;
            }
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
    std::optional<PayloadSummary> held;
    if (state.contains("held_back")) held = PayloadSummary::FromJson(state["held_back"]);
    if (held && (!background || (latest && CompareVersionNames(latest->version_name, held->version_name) > 0))) {
        (void)UpdateState(state_path, [](nlohmann::json& value) { value.erase("held_back"); });
        held.reset();
    }
    // No build the user rolled back from, nor an older one, comes back without a click.
    const auto held_from = [&](const std::string& version_name) {
        return held && CompareVersionNames(version_name, held->version_name) <= 0;
    };
    if (latest && held_from(latest->version_name)) latest.reset();

    if (state.contains("latest_downloaded")) {
        if (const auto downloaded = PayloadSummary::FromJson(state["latest_downloaded"])) {
            const Path directory = store.payload_dir(downloaded->payload_id);
            auto metadata = IsRobloxPayloadId(downloaded->payload_id) ? ReadPayloadMetadata(directory)
                                                                      : Result<PayloadMetadata>(fail("bad id"));
            const bool staged = metadata && CheckLayout(directory) &&
                                metadata->payload_id() == downloaded->payload_id &&
                                metadata->version_name == downloaded->version_name;
            if (staged && (!latest || CompareVersionNames(downloaded->version_name, latest->version_name) > 0)) {
                const bool blocked = background && held && held->payload_id == downloaded->payload_id;
                const bool listed = catalog_.Find(downloaded->version_name, downloaded->client_version) != nullptr;
                if (!blocked && !(options.startup_preflight && !plan.current && !listed)) {
                    latest = ReleaseFor(downloaded->version_name, downloaded->client_version);
                }
            }
        }
    }
    plan.latest = latest;

    const CatalogProfile* preferred = catalog_.Preferred();
    if (preferred != nullptr && held_from(preferred->version_name)) preferred = nullptr;
    const bool latest_newer =
        latest && (!plan.current || CompareVersionNames(latest->version_name, plan.current->version_name) > 0);
    const bool preferred_newer =
        preferred && (!plan.current || CompareVersionNames(preferred->version_name, plan.current->version_name) > 0);
    if (plan.current && !latest_newer && !preferred_newer) {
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
    if (preferred_newer && (!latest_newer || preferred->client_version != latest->client_version)) {
        Candidate candidate;
        candidate.release = ReleaseFor(preferred->version_name, preferred->client_version);
        candidate.listed = true;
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

Path RobloxProduct::RejectionMarker(const Store& store, const std::string& payload_id) const {
    std::string build_id = "unknown";
    if (auto runtime = Runtime(); runtime) build_id = runtime->build_id;
    std::string current_digest = Sha256Hex("");
    auto current = ReadJsonIfExists(store.current_path(), kManifestLimit);
    if (current && current->has_value()) {
        nlohmann::json copy = **current;
        copy.erase("activated_at_epoch");
        current_digest = Sha256Hex(DumpJson(copy));
    }
    const std::string key = Sha256Hex(catalog_.file_sha256 + current_digest).substr(0, 16);
    return RejectionDirectory() / (payload_id + "-" + build_id + "-" + key + ".txt");
}

std::optional<std::string> RobloxProduct::PriorRejection(RunContext& context, const StagedPayload& staged) {
    const Path marker = RejectionMarker(*context.store, staged.summary.payload_id);
    std::error_code error;
    const auto written = std::filesystem::last_write_time(marker, error);
    if (error) return std::nullopt;
    if (std::filesystem::file_time_type::clock::now() - written >= kRejectionLifetime) return std::nullopt;
    auto reason = ReadFileIfExists(marker, kRejectionReasonLimit + 1);
    return reason && reason->has_value() ? **reason : std::string();
}

void RobloxProduct::RecordRejection(RunContext& context, const StagedPayload& staged, const std::string& reason) {
    const Path marker = RejectionMarker(*context.store, staged.summary.payload_id);
    if (!MakeDirectories(RejectionDirectory(), 0700)) return;
    AtomicWriteOptions options;
    options.mode = 0600;
    options.temp_prefix = ".tmp-";
    (void)WriteFileAtomic(marker, reason.substr(0, kRejectionReasonLimit), options);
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
    const CanaryOutcome outcome = RunReadinessLaunch(CanarySettings(), ExecutablePath(staged.directory));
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

Result<std::string> RobloxProduct::RecordPass(RunContext&, const StagedPayload& staged,
                                              const std::vector<CheckResult>& results) {
    if (results.size() != 2) return fail("two passing test launches are required");
    NIGHTCAP_TRY(metadata, ReadPayloadMetadata(staged.directory));
    NIGHTCAP_TRY(runtime, Runtime());
    ApprovalInput input;
    input.metadata = metadata;
    input.canonical_executable = CanonicalExecutable(staged.directory);
    input.runtime = runtime;
    input.log_sha256 = {results[0].log_sha256, results[1].log_sha256};
    input.epoch = NowEpoch();
    return WriteApproval(env_.data_root, input);
}

Result<nlohmann::json> RobloxProduct::ManifestFor(RunContext&, const StagedPayload& staged,
                                                  const std::string& approval_path) {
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
    if (!approval_path.empty()) manifest["approval_path"] = approval_path;
    return manifest;
}

Result<void> RobloxProduct::VerifyForActivation(RunContext&, const StagedPayload& staged,
                                                const std::string& approval_path) {
    NIGHTCAP_TRY_VOID(CheckLayout(staged.directory));
    NIGHTCAP_TRY(metadata, ReadPayloadMetadata(staged.directory));
    const auto known = verified_.find(staged.summary.payload_id);
    const bool trusted = known != verified_.end() && known->second.executable_sha256 == metadata.executable_sha256 &&
                         known->second.tree_sha256 == metadata.tree_sha256 &&
                         known->second.file_count == metadata.file_count;
    if (!trusted) NIGHTCAP_TRY_VOID(VerifyPayloadFull(staged.directory, metadata));
    if (IsListed(metadata)) return {};
    if (approval_path.empty()) {
        return fail("Roblox " + metadata.version_name + " is not in the catalog and has no approval");
    }
    return ValidateApproval(env_.data_root, approval_path, metadata, CanonicalExecutable(staged.directory));
}

std::optional<PayloadSummary> RobloxProduct::ActiveSummary(RunContext& context) {
    auto manifest = ReadJsonIfExists(context.store->current_path(), kManifestLimit);
    if (!manifest || !manifest->has_value()) return std::nullopt;
    return PayloadSummary::FromJson(**manifest);
}

bool RobloxProduct::IsStale(const std::optional<PayloadSummary>& active, const nlohmann::json& state) {
    if (!active) return false;
    const CatalogProfile* preferred = catalog_.Preferred();
    if (preferred != nullptr && CompareVersionNames(preferred->version_name, active->version_name) > 0) return true;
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
    RemoveMatching(env_.data_root / "approvals", ".approval-", &tally);
    RemoveMatching(env_.cache_root / "update", "canary-", &tally);
    RemoveMatching(env_.cache_root / "downloads" / "native-updater", ".update-", &tally);
    RemoveMatching(env_.cache_root / "downloads" / "native-updater", ".native-update-canary-", &tally);
    RemoveMatching(env_.cache_root, ".native-update-canary-", &tally);
    return tally;
}

void RobloxProduct::CollectExtras(RunContext& context) {
    const Store& store = *context.store;
    std::error_code error;
    std::vector<Path> doomed;
    for (std::filesystem::directory_iterator it(env_.data_root / "approvals", error), end; !error && it != end;
         it.increment(error)) {
        const std::string name = it->path().filename().string();
        if (name.size() >= 57 && IsRobloxPayloadId(std::string_view(name).substr(0, 57)) &&
            !std::filesystem::exists(store.payload_dir(name.substr(0, 57)))) {
            doomed.push_back(it->path());
        }
    }
    error.clear();
    for (std::filesystem::directory_iterator it(RejectionDirectory(), error), end; !error && it != end;
         it.increment(error)) {
        std::error_code time_error;
        const auto written = it->last_write_time(time_error);
        if (!time_error && std::filesystem::file_time_type::clock::now() - written >= kRejectionLifetime) {
            doomed.push_back(it->path());
        }
    }
    for (const Path& path : doomed) (void)unlink(path.c_str());
    PruneCanaryLogs(env_.state_root, 10);
}

}  // namespace nightcap::update
