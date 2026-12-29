// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_ROBLOX_CANARY_H_
#define NIGHTCAP_UPDATE_ROBLOX_CANARY_H_

#include <chrono>
#include <functional>
#include <string>
#include <vector>

#include "update/io/util.h"

namespace nightcap::update {

struct CanarySpawn {
    std::vector<std::string> argv;
    std::vector<std::string> environment;
    Path log_path;
    std::chrono::seconds timeout{150};
};

struct CanaryRunResult {
    int spawn_error = 0;
    bool timed_out = false;
    bool signaled = false;
    int code = 0;
};

using CanaryRunner = std::function<CanaryRunResult(const CanarySpawn& spawn)>;
using EnvironmentReader = std::function<std::optional<std::string>(std::string_view name)>;

struct CanaryConfig {
    Path launcher;
    Path system_root;
    Path cache_root;
    Path state_root;
    CanaryRunner runner;
    EnvironmentReader environment;
    std::chrono::seconds timeout{150};
    bool hidden = false;
};

enum class CanaryKind { kPass, kFail, kRetryLater };

struct CanaryOutcome {
    CanaryKind kind = CanaryKind::kFail;
    std::string reason;
    Path log_path;
    std::string log_sha256;
    std::chrono::milliseconds elapsed{0};
};

struct LogVerdict {
    bool all_markers = false;
    bool has_signal = false;
    bool signal_after_exit_request = false;
    std::string problem;
};

CanaryRunResult RunCanaryProcess(const CanarySpawn& spawn);
std::vector<std::string> CanaryEnvironment(const EnvironmentReader& reader, const Path& isolated_root, bool hidden);
Result<LogVerdict> ScanReadinessLog(const Path& log);
CanaryOutcome RunReadinessLaunch(const CanaryConfig& config, const Path& executable);
void PruneCanaryLogs(const Path& state_root, std::size_t keep);
Path CanaryLogDirectory(const Path& state_root);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_ROBLOX_CANARY_H_
