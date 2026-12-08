// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/diagnostics/session_log.h"
#include "nightcap/instance/running_game.h"
#include "nightcap/network/fleasion.h"
#include "nightcap/runtime/roblox_cache.h"
#include "nightcap/settings/services.h"

namespace nightcap::settings {

std::uintmax_t CacheBytes(const CachePaths& paths) { return runtime::RobloxCacheBytes(paths.roblox_data); }

Result<CacheClear> ClearCache(const CachePaths& paths, const std::optional<instance::InstanceDir>& running) {
    NIGHTCAP_TRY(lock, runtime::AcquireRobloxDataLock(paths.lock_file, std::chrono::milliseconds(0)));
    if (!lock) {
        const bool game = running && instance::probe_game(*running).state != instance::GameState::kNotRunning;
        return CacheClear{game ? CacheClearStatus::kInUse : CacheClearStatus::kClearing, 0};
    }
    NIGHTCAP_TRY(bytes, runtime::ClearRobloxCache(*lock, paths.roblox_data));
    return CacheClear{CacheClearStatus::kCleared, bytes};
}

FleasionSetup FleasionSetupFrom(const ValueLookup& lookup) {
    const auto effective = [&](std::string_view key) {
        const Setting* setting = FindSetting(key);
        return setting == nullptr ? Value() : EffectiveValue(*setting, lookup(key));
    };
    FleasionSetup setup;
    const Value enabled = effective("integrations.fleasion.enabled");
    const Value mode = effective("integrations.fleasion.proxy_mode");
    const Value port = effective("integrations.fleasion.proxy_port");
    if (const auto* on = std::get_if<bool>(&enabled)) setup.enabled = *on;
    if (const auto* text = std::get_if<std::string>(&mode)) setup.mode = *text;
    if (const auto* number = std::get_if<std::int64_t>(&port)) setup.port = *number;
    return setup;
}

FleasionReport CheckFleasion(const FleasionSetup& setup, const runtime::Environment& environment,
                             const FleasionProbe& probe) {
    if (!setup.enabled) return {};
    if (setup.mode == "hosts") return {FleasionStatus::kNotChecked, 0};
    if (setup.mode != "env" || setup.port < 1 || setup.port > 65535) return {};
    const int port = static_cast<int>(setup.port);
    if (network::accepts_connections(port, probe.timeout)) return {FleasionStatus::kRunning, port};
    const std::optional<bool> sober = network::sober_installed(environment, probe.home, probe.system_flatpak);
    return {sober == false ? FleasionStatus::kNeedsSober : FleasionStatus::kNotRunning, port};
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
