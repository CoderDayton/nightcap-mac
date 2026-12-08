// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_STORE_H_
#define NIGHTCAP_UPDATE_STORE_H_

#include <chrono>
#include <functional>
#include <set>
#include <string>

#include "update/io/file_lock.h"
#include "update/io/util.h"

namespace nightcap::update {

constexpr std::uint64_t kManifestLimit = 1 * kMiB;
constexpr std::size_t kMaximumKeptPayloads = 4;

struct ManifestPair {
    std::optional<nlohmann::json> current;
    std::optional<nlohmann::json> previous_good;
};

struct StaleCleanup {
    std::size_t count = 0;
    std::uint64_t bytes = 0;
};

struct GcPlan {
    std::set<std::string> keep_always;
    std::set<std::string> keep_if_room;
    std::size_t cap = kMaximumKeptPayloads;
};

struct GcReport {
    std::size_t removed_payloads = 0;
    std::uint64_t freed_bytes = 0;
};

struct PublishOutcome {
    bool reused_existing = false;
    bool quarantined_existing = false;
};

class Store {
public:
    using PayloadIdPredicate = std::function<bool(std::string_view)>;

    Store(Path root, PayloadIdPredicate is_payload_id, std::chrono::milliseconds lock_wait = std::chrono::seconds(30),
          std::function<void()> on_lock_busy = {});

    const Path& root() const { return root_; }
    Path payloads_dir() const { return root_ / "payloads"; }
    Path quarantine_dir() const { return root_ / "quarantine"; }
    Path current_path() const { return root_ / "current.json"; }
    Path previous_good_path() const { return root_ / "previous_good.json"; }
    Path payload_dir(std::string_view payload_id) const { return payloads_dir() / std::string(payload_id); }

    Result<FileLock> Lock() const;

    Result<ManifestPair> ReadPair() const;
    Result<std::optional<nlohmann::json>> ReadManifest(const Path& file) const;
    Result<void> ResolveInterruptedPromotion() const;
    Result<StaleCleanup> RemoveStaleStages() const;
    Result<Path> CreateStage(const std::string& label) const;

    Result<PublishOutcome> Publish(const Path& stage, const std::string& payload_id,
                                   const std::function<bool(const Path& existing)>& same_as_existing) const;
    Result<void> Activate(const nlohmann::json& manifest, const std::function<Result<void>()>& verify) const;
    Result<std::pair<std::optional<std::string>, std::string>> Rollback(
        const std::function<Result<void>(const nlohmann::json& previous)>& verify) const;
    Result<void> WriteCurrentOnly(const nlohmann::json& expected, const nlohmann::json& manifest) const;
    Result<GcReport> CollectGarbage(const GcPlan& plan) const;

private:
    Result<void> ActivateLocked(const nlohmann::json& manifest) const;

    Path root_;
    PayloadIdPredicate is_payload_id_;
    std::chrono::milliseconds lock_wait_;
    std::function<void()> on_lock_busy_;
};

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_STORE_H_
