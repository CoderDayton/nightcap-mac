// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/core/store.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>

#include "update/io/atomic_file.h"

namespace nightcap::update {
namespace {

std::atomic<unsigned> g_stage_counter{0};

std::string SafeLabel(const std::string& label) {
    std::string safe;
    for (const char c : label) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' ||
                        c == '_' || c == '.';
        safe.push_back(ok ? c : '_');
    }
    return safe;
}

std::string PayloadIdOf(const nlohmann::json& manifest) {
    const auto it = manifest.find("payload_id");
    return it != manifest.end() && it->is_string() ? it->get<std::string>() : std::string();
}

}

Store::Store(Path root, PayloadIdPredicate is_payload_id, std::chrono::milliseconds lock_wait,
             std::function<void()> on_lock_busy)
    : root_(std::move(root)),
      is_payload_id_(std::move(is_payload_id)),
      lock_wait_(lock_wait),
      on_lock_busy_(std::move(on_lock_busy)) {}

Result<FileLock> Store::Lock() const {
    NIGHTCAP_TRY_VOID(MakeDirectories(root_, 0700));
    NIGHTCAP_TRY(lock, AcquireFileLock(root_ / ".payload-store.lock", lock_wait_, on_lock_busy_));
    if (!lock) return fail("the payload store lock " + (root_ / ".payload-store.lock").string() + " is busy");
    return std::move(*lock);
}

Result<std::optional<nlohmann::json>> Store::ReadManifest(const Path& file) const {
    NIGHTCAP_TRY(loaded, ReadJsonIfExists(file, kManifestLimit));
    if (!loaded) return std::optional<nlohmann::json>();
    const nlohmann::json& m = *loaded;
    const auto schema = m.find("schema_version");
    if (schema == m.end() || !schema->is_number_integer() || schema->get<long long>() != 1) {
        return fail(file.string() + ": schema_version must be 1");
    }
    const std::string id = PayloadIdOf(m);
    if (!IsPayloadIdToken(id)) return fail(file.string() + ": payload_id is not valid");
    const auto path = m.find("payload_path");
    if (path == m.end() || !path->is_string() || path->get<std::string>() != "payloads/" + id) {
        return fail(file.string() + ": payload_path does not match payload_id");
    }
    return loaded;
}

Result<ManifestPair> Store::ReadPair() const {
    NIGHTCAP_TRY(lock, Lock());
    ManifestPair pair;
    NIGHTCAP_TRY(current, ReadManifest(current_path()));
    NIGHTCAP_TRY(previous, ReadManifest(previous_good_path()));
    pair.current = std::move(current);
    pair.previous_good = std::move(previous);
    return pair;
}

Result<void> Store::ResolveInterruptedPromotion() const {
    const Path recovery = root_ / ".previous_good-recovery.json";
    const Path absent = root_ / ".previous_good-recovery.absent";
    struct stat info{};
    const bool has_recovery = lstat(recovery.c_str(), &info) == 0;
    const bool has_absent = lstat(absent.c_str(), &info) == 0;
    if (!has_recovery && !has_absent) return {};
    NIGHTCAP_TRY(lock, Lock());
    const auto read_id = [](const Path& file) {
        auto loaded = ReadJsonIfExists(file, kManifestLimit);
        return loaded && loaded->has_value() ? PayloadIdOf(**loaded) : std::string();
    };
    const std::string current_id = read_id(current_path());
    const std::string previous_id = read_id(previous_good_path());
    if (!current_id.empty() && current_id == previous_id) {
        if (has_recovery) {
            NIGHTCAP_TRY(bytes, ReadFileBounded(recovery, kManifestLimit));
            NIGHTCAP_TRY_VOID(WriteFileAtomic(previous_good_path(), bytes));
        } else if (unlink(previous_good_path().c_str()) != 0 && errno != ENOENT) {
            return fail("cannot remove " + previous_good_path().string() + ": " + StrError(errno));
        }
    }
    if (has_recovery) (void)unlink(recovery.c_str());
    if (has_absent) (void)unlink(absent.c_str());
    Log("  [update] resolved an interrupted promotion");
    return {};
}

Result<StaleCleanup> Store::RemoveStaleStages() const {
    StaleCleanup cleanup;
    std::error_code error;
    std::vector<Path> doomed;
    for (std::filesystem::directory_iterator it(payloads_dir(), error), end; !error && it != end; it.increment(error)) {
        if (it->path().filename().string().rfind(".stage-", 0) == 0) doomed.push_back(it->path());
    }
    error.clear();
    for (std::filesystem::directory_iterator it(root_, error), end; !error && it != end; it.increment(error)) {
        if (it->path().filename().string().rfind(".manifest-", 0) == 0) doomed.push_back(it->path());
    }
    for (const Path& path : doomed) {
        std::uint64_t bytes = 0;
        NIGHTCAP_TRY_VOID(RemoveTreeWritable(path, &bytes));
        ++cleanup.count;
        cleanup.bytes += bytes;
    }
    return cleanup;
}

Result<Path> Store::CreateStage(const std::string& label) const {
    NIGHTCAP_TRY_VOID(MakeDirectories(payloads_dir(), 0755));
    const Path stage = payloads_dir() / (".stage-" + SafeLabel(label) + "-" + std::to_string(getpid()) + "-" +
                                         std::to_string(g_stage_counter.fetch_add(1)));
    if (mkdir(stage.c_str(), 0700) != 0) return fail("cannot create " + stage.string() + ": " + StrError(errno));
    return stage;
}

Result<PublishOutcome> Store::Publish(const Path& stage, const std::string& payload_id,
                                      const std::function<bool(const Path& existing)>& same_as_existing) const {
    NIGHTCAP_TRY(lock, Lock());
    PublishOutcome outcome;
    const Path target = payload_dir(payload_id);
    Path moved;
    mode_t mode = 0;
    struct stat info{};
    if (lstat(target.c_str(), &info) == 0) {
        if (same_as_existing && same_as_existing(target)) {
            NIGHTCAP_TRY_VOID(RemoveTreeWritable(stage));
            outcome.reused_existing = true;
            return outcome;
        }
        NIGHTCAP_TRY_VOID(MakeDirectories(quarantine_dir(), 0700));
        moved = quarantine_dir() / (payload_id + "-" + std::to_string(NowEpoch()) + "-" + std::to_string(getpid()));
        mode = info.st_mode & 07777;
        (void)chmod(target.c_str(), mode | S_IWUSR);
        if (rename(target.c_str(), moved.c_str()) != 0) {
            const int error = errno;
            (void)chmod(target.c_str(), mode);
            return fail("cannot move " + target.string() + " to quarantine: " + StrError(error));
        }
        (void)chmod(moved.c_str(), mode);
        outcome.quarantined_existing = true;
    }
    const auto restore = [&] {
        if (moved.empty() || Crashed()) return;
        (void)chmod(moved.c_str(), mode | S_IWUSR);
        if (rename(moved.c_str(), target.c_str()) == 0) (void)chmod(target.c_str(), mode);
    };
    if (FaultAt("stage.publish")) {
        restore();
        return fail("injected failure publishing " + target.string());
    }
    if (rename(stage.c_str(), target.c_str()) != 0) {
        const int error = errno;
        restore();
        return fail("cannot publish " + target.string() + ": " + StrError(error));
    }
    NIGHTCAP_TRY_VOID(SyncDirectory(payloads_dir()));
    return outcome;
}

Result<void> Store::ActivateLocked(const nlohmann::json& manifest) const {
    NIGHTCAP_TRY(current, ReadManifest(current_path()));
    const std::string bytes = DumpJson(manifest);
    if (!current) return WriteFileAtomic(current_path(), bytes);
    if (PayloadIdOf(*current) == PayloadIdOf(manifest)) return WriteFileAtomic(current_path(), bytes);
    NIGHTCAP_TRY(current_bytes, ReadFileBounded(current_path(), kManifestLimit));
    NIGHTCAP_TRY(previous_bytes, ReadFileIfExists(previous_good_path(), kManifestLimit));
    NIGHTCAP_TRY_VOID(WriteFileAtomic(previous_good_path(), current_bytes));
    if (auto written = WriteFileAtomic(current_path(), bytes); !written) {
        if (!Crashed()) {
            if (previous_bytes) {
                (void)WriteFileAtomic(previous_good_path(), *previous_bytes);
            } else {
                (void)unlink(previous_good_path().c_str());
            }
        }
        return written;
    }
    return {};
}

Result<void> Store::Activate(const nlohmann::json& manifest, const std::function<Result<void>()>& verify) const {
    NIGHTCAP_TRY(lock, Lock());
    if (verify) NIGHTCAP_TRY_VOID(verify());
    return ActivateLocked(manifest);
}

Result<void> Store::WriteCurrentOnly(const nlohmann::json& expected, const nlohmann::json& manifest) const {
    NIGHTCAP_TRY(lock, Lock());
    NIGHTCAP_TRY(current, ReadManifest(current_path()));
    if (!current || *current != expected) return {};
    return WriteFileAtomic(current_path(), DumpJson(manifest));
}

Result<std::pair<std::optional<std::string>, std::string>> Store::Rollback(
    const std::function<Result<void>(const nlohmann::json& previous)>& verify) const {
    NIGHTCAP_TRY(lock, Lock());
    NIGHTCAP_TRY(previous, ReadManifest(previous_good_path()));
    if (!previous) return fail("no previous-good payload");
    NIGHTCAP_TRY(current, ReadManifest(current_path()));
    if (verify) NIGHTCAP_TRY_VOID(verify(*previous));
    NIGHTCAP_TRY(bytes, ReadFileBounded(previous_good_path(), kManifestLimit));
    NIGHTCAP_TRY_VOID(WriteFileAtomic(current_path(), bytes));
    std::optional<std::string> before;
    if (current) before = PayloadIdOf(*current);
    return std::make_pair(before, PayloadIdOf(*previous));
}

Result<GcReport> Store::CollectGarbage(const GcPlan& plan) const {
    NIGHTCAP_TRY(lock, Lock());
    GcReport report;
    std::error_code error;
    std::vector<std::pair<std::filesystem::file_time_type, std::string>> optional_kept;
    std::size_t kept = 0;
    std::vector<Path> entries;
    for (std::filesystem::directory_iterator it(payloads_dir(), error), end; !error && it != end; it.increment(error)) {
        entries.push_back(it->path());
    }
    for (const Path& path : entries) {
        const std::string name = path.filename().string();
        if (name.rfind(".stage-", 0) == 0) {
            NIGHTCAP_TRY_VOID(RemoveTreeWritable(path, &report.freed_bytes));
            continue;
        }
        if (!is_payload_id_(name)) continue;
        if (plan.keep_always.count(name) != 0) {
            ++kept;
        } else if (plan.keep_if_room.count(name) != 0) {
            ++kept;
            std::error_code time_error;
            optional_kept.emplace_back(std::filesystem::last_write_time(path, time_error), name);
        } else {
            NIGHTCAP_TRY_VOID(RemoveTreeWritable(path, &report.freed_bytes));
            ++report.removed_payloads;
        }
    }
    std::sort(optional_kept.begin(), optional_kept.end());
    for (const auto& [time, name] : optional_kept) {
        if (kept <= plan.cap) break;
        NIGHTCAP_TRY_VOID(RemoveTreeWritable(payload_dir(name), &report.freed_bytes));
        ++report.removed_payloads;
        --kept;
    }
    error.clear();
    std::vector<Path> quarantined;
    for (std::filesystem::directory_iterator it(quarantine_dir(), error), end; !error && it != end;
         it.increment(error)) {
        quarantined.push_back(it->path());
    }
    for (const Path& path : quarantined) NIGHTCAP_TRY_VOID(RemoveTreeWritable(path, &report.freed_bytes));
    return report;
}

}
