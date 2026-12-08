// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/nightcap/product.h"

#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>

#include "update/core/state_file.h"
#include "update/io/atomic_file.h"

namespace nightcap::update {
namespace {

constexpr std::uint64_t kMaxAssetBytes = 2048 * kMiB;
constexpr std::uint64_t kMaxSumsBytes = 64 * 1024;
const std::vector<std::string> kGithubHosts = {
    "github.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com"};

DownloadRequest SmallRequest(const std::string& url, std::uint64_t limit) {
    DownloadRequest request;
    request.url = url;
    request.allowed_hosts = kGithubHosts;
    request.allowed_hosts.emplace_back("api.github.com");
    request.max_bytes = limit;
    request.connect_timeout = std::chrono::seconds(5);
    request.total_timeout = std::chrono::seconds(20);
    request.attempts = 2;
    return request;
}

// Copies `from` to `to` (created 0600, no clobber) and syncs it.
Result<void> CopyFile(const Path& from, const Path& to) {
    const int in = open(from.c_str(), O_RDONLY | O_CLOEXEC);
    if (in < 0) return fail("cannot read " + from.string() + ": " + StrError(errno));
    const int out = open(to.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (out < 0) {
        const int error = errno;
        close(in);
        return fail("cannot create " + to.string() + ": " + StrError(error));
    }
    std::string failure;
    char buffer[1 << 16];
    for (;;) {
        const ssize_t got = read(in, buffer, sizeof buffer);
        if (got == 0) break;
        if (got < 0) {
            if (errno == EINTR) continue;
            failure = "cannot read " + from.string() + ": " + StrError(errno);
            break;
        }
        for (ssize_t done = 0; done < got && failure.empty();) {
            const ssize_t wrote = write(out, buffer + done, static_cast<std::size_t>(got - done));
            if (wrote < 0 && errno == EINTR) continue;
            if (wrote <= 0)
                failure = "cannot write " + to.string() + ": " + StrError(errno);
            else
                done += wrote;
        }
        if (!failure.empty()) break;
    }
    if (failure.empty() && fsync(out) != 0) failure = "cannot sync " + to.string() + ": " + StrError(errno);
    close(in);
    if (close(out) != 0 && failure.empty()) failure = "cannot write " + to.string() + ": " + StrError(errno);
    if (!failure.empty()) {
        (void)unlink(to.c_str());
        return fail(failure);
    }
    return {};
}

Result<void> RequireSha(const Path& file, const std::string& sha256) {
    NIGHTCAP_TRY(actual, Sha256File(file));
    if (actual != sha256) return fail(file.filename().string() + " does not match the signed SHA256SUMS");
    return {};
}

std::string PkexecFailure(int status) {
    if (status == 126) return "the administrator prompt was dismissed";
    if (status == 127) return "the administrator password was not accepted, or no authentication agent is running";
    return "the package manager exited with status " + std::to_string(status);
}

}  // namespace

nlohmann::json NightcapStatus::ToJson() const {
    return {
        {"installed", installed},
        {"latest", latest ? nlohmann::json(*latest) : nlohmann::json(nullptr)},
        {"page", page},
        {"kind", std::string(InstallKindName(method.kind))},
        {"package", method.package},
        {"checked_at", checked_at},
        {"newer", newer},
        {"can_install", can_install},
        {"command", method.command},
        {"note", note}};
}

NightcapProduct::NightcapProduct(NightcapEnvironment environment) : env_(std::move(environment)) {
    if (!env_.fetch) env_.fetch = DownloadToMemory;
    if (!env_.now) env_.now = NowEpoch;
    if (!env_.download) {
        env_.download = [](RunContext& context, const Candidate& candidate, const Path& destination) -> Result<void> {
            DownloadRequest request;
            request.url = candidate.release.url;
            request.allowed_hosts = candidate.release.allowed_hosts;
            request.max_bytes = candidate.release.max_bytes;
            request.expected_size = candidate.release.expected_size;
            request.expected_sha256 = candidate.release.expected_sha256;
            Progress* progress = context.progress;
            request.on_progress = [progress](std::uint64_t received, std::uint64_t total) {
                if (progress != nullptr) progress->Download("Nightcap", received, total);
            };
            request.on_retry = [progress] {
                if (progress != nullptr) progress->Send("Retrying Nightcap download...");
            };
            return DownloadToFile(request, destination);
        };
    }
}

bool NightcapProduct::IsPayloadId(std::string_view id) const {
    return id.rfind("nightcap-", 0) == 0 && IsPayloadIdToken(id);
}

int NightcapProduct::Compare(std::string_view a, std::string_view b) const { return CompareVersions(a, b).value_or(0); }

std::string NightcapProduct::PayloadId(const std::string& version) const {
    return "nightcap-" + version + "-" + std::string(InstallKindName(env_.method.kind));
}

Result<NightcapRelease> NightcapProduct::FetchLatest() {
    DownloadRequest request = SmallRequest(kLatestReleaseUrl, 512 * 1024);
    request.accept = "application/vnd.github+json";
    NIGHTCAP_TRY(body, env_.fetch(request));
    NIGHTCAP_TRY(release, ParseLatestRelease(body));
    nlohmann::json assets = nlohmann::json::array();
    for (const ReleaseAsset& asset : release.assets) assets.push_back(asset.name);
    NIGHTCAP_TRY_VOID(MakeDirectories(StoreRoot(), 0700));
    (void)WriteFileAtomic(
        LatestFile(),
        DumpJson(
            {{"checked_at", env_.now()}, {"version", release.version}, {"page", release.page}, {"assets", assets}}),
        {.mode = 0600, .temp_prefix = ".latest-"});
    return release;
}

Result<NightcapStatus> NightcapProduct::Check(bool force) {
    NightcapStatus status;
    status.installed = env_.running_version;
    status.method = env_.method;
    std::vector<std::string> assets;
    auto release = FetchLatest();
    if (release) {
        status.latest = release->version;
        status.page = release->page;
        status.checked_at = env_.now();
        for (const ReleaseAsset& asset : release->assets) assets.push_back(asset.name);
    } else {
        auto cached = ReadJsonIfExists(LatestFile(), kMaxSumsBytes);
        const nlohmann::json* last = cached && cached->has_value() && (**cached).is_object() ? &**cached : nullptr;
        if (force || last == nullptr) return fail(release.error().message);
        if (const auto at = last->find("checked_at"); at != last->end() && at->is_number_integer()) {
            status.checked_at = at->get<std::int64_t>();
        }
        if (const auto version = last->find("version"); version != last->end() && version->is_string()) {
            status.latest = version->get<std::string>();
        }
        if (const auto page = last->find("page"); page != last->end() && page->is_string()) status.page = *page;
        if (const auto names = last->find("assets"); names != last->end() && names->is_array()) {
            for (const nlohmann::json& name : *names) {
                if (name.is_string()) assets.push_back(name);
            }
        }
    }
    status.newer = status.latest && CompareVersions(*status.latest, status.installed).value_or(0) > 0;
    if (!env_.method.self_update) {
        status.note = env_.method.reason;
    } else if (env_.public_key_pem.empty()) {
        status.note = "This build has no release key, so it cannot check a download.";
    } else if (status.newer) {
        const auto asset = AssetNameFor(env_.method, *status.latest);
        const bool listed = asset && std::find(assets.begin(), assets.end(), *asset) != assets.end();
        status.can_install = listed;
        if (!listed) status.note = "Nightcap " + *status.latest + " has no download for this install.";
    }
    return status;
}

Result<void> NightcapProduct::LoadPolicy(RunContext&) {
    if (!env_.method.self_update) return fail(env_.method.reason);
    if (env_.public_key_pem.empty()) return fail("this build has no release key, so it cannot check a download");
    return {};
}

Result<NightcapProduct::Verified> NightcapProduct::VerifyRelease(const NightcapRelease& release) {
    const auto name = AssetNameFor(env_.method, release.version);
    const ReleaseAsset* asset = name ? release.Find(*name) : nullptr;
    if (asset == nullptr) return fail("Nightcap " + release.version + " has no download for this install");
    const ReleaseAsset* sums = release.Find(kSumsAsset);
    const ReleaseAsset* signature = release.Find(kSumsSignatureAsset);
    if (sums == nullptr || signature == nullptr) return fail("Nightcap " + release.version + " is not signed");
    NIGHTCAP_TRY(sums_text, env_.fetch(SmallRequest(sums->url, kMaxSumsBytes)));
    NIGHTCAP_TRY(signature_bytes, env_.fetch(SmallRequest(signature->url, 1024)));
    NIGHTCAP_TRY_VOID(VerifyEd25519(sums_text, signature_bytes, env_.public_key_pem));
    NIGHTCAP_TRY(table, ParseSums(sums_text));
    const auto entry = table.find(*name);
    if (entry == table.end()) return fail("the signed SHA256SUMS does not list " + *name);
    return Verified{release, *name, entry->second};
}

Result<Plan> NightcapProduct::MakePlan(RunContext& context) {
    Plan plan;
    NIGHTCAP_TRY(release, FetchLatest());
    // An earlier run may have installed a release this process is too old to be.
    const std::string installed = ActiveSummary(context)->version_name;
    if (CompareVersions(release.version, installed).value_or(0) <= 0) {
        plan.finished = true;
        plan.message = installed == env_.running_version
                           ? "Nightcap " + installed + " is the newest release"
                           : "Nightcap " + installed + " is installed; restart Nightcap to use it";
        return plan;
    }
    NIGHTCAP_TRY(verified, VerifyRelease(release));
    const ReleaseAsset* asset = verified.release.Find(verified.asset);
    Candidate candidate;
    candidate.listed = true;
    candidate.release.version_name = release.version;
    candidate.release.client_version = std::string(InstallKindName(env_.method.kind));
    candidate.release.url = asset->url;
    candidate.release.allowed_hosts = kGithubHosts;
    candidate.release.max_bytes = kMaxAssetBytes;
    candidate.release.expected_size = asset->size;
    candidate.release.expected_sha256 = verified.sha256;
    plan.candidates.push_back(std::move(candidate));
    planned_ = std::move(verified);
    return plan;
}

Result<std::optional<StagedPayload>> NightcapProduct::FindStaged(RunContext& context, const Candidate& candidate) {
    if (!planned_) return std::optional<StagedPayload>();
    const Path directory = context.store->payload_dir(PayloadId(candidate.release.version_name));
    const Path file = directory / planned_->asset;
    if (!RequireSha(file, planned_->sha256)) return std::optional<StagedPayload>();
    return std::optional<StagedPayload>(StagedPayload{
        {PayloadId(candidate.release.version_name), candidate.release.version_name, candidate.release.client_version},
        directory});
}

Path NightcapProduct::ArchivePath(RunContext& context, const Candidate& candidate) {
    return context.cache_dir / "nightcap" / candidate.release.version_name / (planned_ ? planned_->asset : "download");
}

Result<void> NightcapProduct::Download(RunContext& context, const Candidate& candidate, const Path& destination) {
    NIGHTCAP_TRY_VOID(MakeDirectories(destination.parent_path(), 0700));
    return env_.download(context, candidate, destination);
}

Result<StagedPayload> NightcapProduct::Unpack(RunContext& context, const Candidate& candidate, const Path& archive) {
    if (!planned_) return fail("no Nightcap release is planned");
    NIGHTCAP_TRY_VOID(RequireSha(archive, planned_->sha256));
    const Store& store = *context.store;
    const std::string id = PayloadId(candidate.release.version_name);
    NIGHTCAP_TRY(stage, store.CreateStage(id));
    const Path staged = stage / planned_->asset;
    if (rename(archive.c_str(), staged.c_str()) != 0) {
        if (auto copied = CopyFile(archive, staged); !copied) {
            (void)RemoveTreeWritable(stage);
            return std::unexpected(copied.error());
        }
    }
    (void)chmod(staged.c_str(), 0444);
    (void)chmod(stage.c_str(), 0555);
    const std::string sha = planned_->sha256;
    auto published = store.Publish(stage, id, [&](const Path& existing) {
        return static_cast<bool>(RequireSha(existing / staged.filename(), sha));
    });
    if (!published) {
        (void)RemoveTreeWritable(stage);
        return std::unexpected(published.error());
    }
    return StagedPayload{{id, candidate.release.version_name, candidate.release.client_version}, store.payload_dir(id)};
}

Acceptance NightcapProduct::Accept(RunContext&, const StagedPayload& staged, const Candidate&) {
    if (!planned_) return {AcceptKind::kRejected, "no Nightcap release is planned"};
    if (auto checked = RequireSha(staged.directory / planned_->asset, planned_->sha256); !checked) {
        return {AcceptKind::kRejected, checked.error().message};
    }
    return {AcceptKind::kListed, ""};
}

CheckResult NightcapProduct::ReadinessCheck(RunContext&, const StagedPayload&, int) {
    return {CheckKind::kFail, "Nightcap releases are signed, not test-launched", {}, {}, {}};
}

Result<nlohmann::json> NightcapProduct::ManifestFor(RunContext&, const StagedPayload& staged, const std::string&) {
    if (!planned_) return fail("no Nightcap release is planned");
    return nlohmann::json{
        {"schema_version", 1},
        {"payload_id", staged.summary.payload_id},
        {"payload_path", "payloads/" + staged.summary.payload_id},
        {"version_name", staged.summary.version_name},
        {"client_version", staged.summary.client_version},
        {"asset", planned_->asset},
        {"asset_sha256", planned_->sha256},
        {"activated_at_epoch", env_.now()}};
}

Result<void> NightcapProduct::VerifyForActivation(RunContext&, const StagedPayload& staged, const std::string&) {
    if (!planned_) return fail("no Nightcap release is planned");
    return RequireSha(staged.directory / planned_->asset, planned_->sha256);
}

Result<void> NightcapProduct::Install(RunContext&, const StagedPayload& staged) {
    if (!planned_) return fail("no Nightcap release is planned");
    const Path file = staged.directory / planned_->asset;
    NIGHTCAP_TRY_VOID(RequireSha(file, planned_->sha256));
    if (env_.method.kind == InstallKind::kAppImage) return InstallAppImage(file);
    return InstallPackage(file);
}

// The new file goes next to the AppImage and is renamed over it, so the AppImage is whole at every moment; the
// running copy keeps its open file. The old one stays as <name>.previous.
Result<void> NightcapProduct::InstallAppImage(const Path& file) {
    const Path target = env_.method.appimage;
    const Path previous = target.string() + ".previous";
    const Path incoming =
        target.parent_path() / ("." + target.filename().string() + ".new-" + std::to_string(getpid()));
    (void)unlink(incoming.c_str());
    NIGHTCAP_TRY_VOID(CopyFile(file, incoming));
    if (chmod(incoming.c_str(), 0755) != 0) {
        const int error = errno;
        (void)unlink(incoming.c_str());
        return fail("cannot make " + incoming.string() + " executable: " + StrError(error));
    }
    if (auto checked = RequireSha(incoming, planned_->sha256); !checked) {
        (void)unlink(incoming.c_str());
        return checked;
    }
    (void)unlink(previous.c_str());
    if (link(target.c_str(), previous.c_str()) != 0) {
        Log("[native-updater] warning: cannot keep " + previous.string() + ": " + StrError(errno));
    }
    if (rename(incoming.c_str(), target.c_str()) != 0) {
        const int error = errno;
        (void)unlink(incoming.c_str());
        return fail("cannot replace " + target.string() + ": " + StrError(error));
    }
    return SyncDirectory(target.parent_path());
}

Result<void> NightcapProduct::InstallPackage(const Path& file) {
    std::vector<std::string> argv = {"pkexec"};
    switch (env_.method.kind) {
    case InstallKind::kArch: argv.insert(argv.end(), {"pacman", "-U", "--noconfirm"}); break;
    case InstallKind::kDeb: argv.insert(argv.end(), {"apt-get", "install", "-y"}); break;
    case InstallKind::kRpm: argv.insert(argv.end(), {"dnf", "install", "-y"}); break;
    default: return fail("Nightcap cannot install this kind of update");
    }
    argv.push_back(file.string());
    if (!env_.run) return fail("cannot run the package manager");
    NIGHTCAP_TRY(status, env_.run(argv));
    if (status != 0) return fail(PkexecFailure(status));
    return {};
}

bool NightcapProduct::Updated(const RunOutcome& outcome) const {
    if (outcome.exit_code != 0) return false;
    if (!outcome.installed_version.empty()) return true;
    return !outcome.active_payload_id.empty() && outcome.active_payload_id != PayloadId(env_.running_version);
}

std::optional<PayloadSummary> NightcapProduct::ActiveSummary(RunContext& context) {
    PayloadSummary running{
        PayloadId(env_.running_version), env_.running_version, std::string(InstallKindName(env_.method.kind))};
    auto pair = context.store->ReadPair();
    if (!pair || !pair->current) return running;
    auto installed = PayloadSummary::FromJson(*pair->current);
    if (!installed || Compare(installed->version_name, env_.running_version) <= 0) return running;
    return installed;
}

CleanupTally NightcapProduct::CleanStale(RunContext&) {
    CleanupTally tally;
    if (env_.method.kind != InstallKind::kAppImage) return tally;
    const Path directory = env_.method.appimage.parent_path();
    const std::string prefix = "." + env_.method.appimage.filename().string() + ".new-";
    std::error_code error;
    for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error)) {
        const std::string name = it->path().filename().string();
        if (name.rfind(prefix, 0) != 0) continue;
        const std::string pid = name.substr(prefix.size());
        if (pid.empty() || pid.size() > 9 || pid.find_first_not_of("0123456789") != std::string::npos) continue;
        if (kill(static_cast<pid_t>(std::stol(pid)), 0) == 0) continue;
        struct stat info{};
        if (lstat(it->path().c_str(), &info) == 0) tally.bytes += static_cast<std::uint64_t>(info.st_size);
        if (unlink(it->path().c_str()) == 0) ++tally.count;
    }
    return tally;
}

// An installed release lives in its own place, so its copy in the store only takes room.
void NightcapProduct::CollectExtras(RunContext& context) {
    std::error_code error;
    std::vector<Path> doomed;
    for (std::filesystem::directory_iterator it(context.store->payloads_dir(), error), end; !error && it != end;
         it.increment(error)) {
        if (IsPayloadId(it->path().filename().string())) doomed.push_back(it->path());
    }
    for (const Path& path : doomed) (void)RemoveTreeWritable(path);
}

}  // namespace nightcap::update
