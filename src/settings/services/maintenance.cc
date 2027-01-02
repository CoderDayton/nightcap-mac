// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <filesystem>
#include <optional>
#include <system_error>
#include <utility>

#include "nightcap/diagnostics/session_log.h"
#include "nightcap/instance/instance_lock.h"
#include "nightcap/instance/running_game.h"
#include "nightcap/runtime/roblox_cache.h"
#include "nightcap/settings/services.h"

namespace nightcap::settings {

std::uintmax_t CacheBytes(const CachePaths& paths) {
    return runtime::RobloxCacheBytes(paths.roblox_data) + runtime::RobloxCacheBytes(paths.roblox_temporary) +
           (paths.studio_temporary.empty() ? 0 : runtime::RobloxCacheBytes(paths.studio_temporary));
}

Result<CacheClear> ClearCache(const CachePaths& paths, const std::optional<instance::InstanceDir>& running) {
    NIGHTCAP_TRY(lock, runtime::AcquireRobloxDataLock(paths.lock_file, std::chrono::milliseconds(0)));
    if (!lock) {
        const bool game = running && instance::probe_game(*running).state != instance::GameState::kNotRunning;
        return CacheClear{game ? CacheClearStatus::kInUse : CacheClearStatus::kClearing, 0};
    }
    // Held until the clear is done, so Studio can't start on a cache that is going away.
    std::optional<instance::InstanceLock> studio_lock;
    if (std::error_code error; std::filesystem::is_directory(paths.studio_lock.parent_path(), error)) {
        Result<instance::InstanceLock> held = instance::InstanceLock::acquire(paths.studio_lock);
        if (!held || !held->owned()) return CacheClear{CacheClearStatus::kInUse, 0};
        studio_lock.emplace(std::move(*held));
    }
    // Each is tried before any error is reported.
    const Result<std::uintmax_t> data = runtime::ClearRobloxCache(*lock, paths.roblox_data);
    const Result<std::uintmax_t> temporary = runtime::ClearRobloxCache(*lock, paths.roblox_temporary);
    const Result<std::uintmax_t> studio = paths.studio_temporary.empty()
                                              ? Result<std::uintmax_t>(0)
                                              : runtime::ClearRobloxCache(*lock, paths.studio_temporary);
    if (!data) return std::unexpected(data.error());
    if (!temporary) return std::unexpected(temporary.error());
    if (!studio) return std::unexpected(studio.error());
    return CacheClear{CacheClearStatus::kCleared, *data + *temporary + *studio};
}

RunningNightcap RunningNightcap::FromEnvironment() {
    return RunningNightcap(instance::InstanceDir::from_environment());
}

RunningProbe RunningNightcap::Probe() const {
    if (!dir_) return {};
    switch (instance::probe_game(*dir_).state) {
    case instance::GameState::kNotRunning: return {};
    case instance::GameState::kRunning: return {RunningState::kRunning, {}};
    case instance::GameState::kUnreachable: break;
    }
    return {RunningState::kUnreachable, "Nightcap is running but did not answer"};
}

Result<void> RunningNightcap::Restart(std::chrono::milliseconds timeout, std::stop_token stop) const {
    if (!dir_) return fail("Nightcap is not running");
    if (stop.stop_requested()) return fail("cancelled");
    return instance::restart_game(*dir_, timeout);
}

Result<void> RunningNightcap::Stop(std::chrono::milliseconds timeout, std::stop_token stop) const {
    if (!dir_) return {};
    if (stop.stop_requested()) return fail("cancelled");
    return instance::stop_game(*dir_, timeout);
}

Result<void> RunningNightcap::ShowLocation() const {
    if (!dir_) return fail("Nightcap is not running");
    return instance::request_show_location(*dir_);
}

LogFiles SessionLogs(const std::filesystem::path& logs_root) {
    LogFiles files{logs_root, std::nullopt};
    std::error_code error;
    const std::filesystem::path latest = logs_root / "latest.log";
    if (std::filesystem::exists(latest, error)) files.latest = std::filesystem::canonical(latest, error);
    if (error) files.latest.reset();
    return files;
}

Result<std::string> LatestLogTail(const std::filesystem::path& logs_root, std::size_t max_bytes) {
    return diagnostics::ReadLatestSessionLog(logs_root, max_bytes);
}

}
