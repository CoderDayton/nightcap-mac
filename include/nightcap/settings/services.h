// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/instance/instance_dir.h"
#include "nightcap/runtime/env.h"
#include "nightcap/settings/schema.h"

namespace nightcap::settings {

struct CachePaths {
    std::filesystem::path roblox_data;
    std::filesystem::path lock_file;
};

enum class CacheClearStatus { kCleared, kInUse, kClearing };

struct CacheClear {
    CacheClearStatus status = CacheClearStatus::kCleared;
    std::uintmax_t bytes = 0;
};

std::uintmax_t CacheBytes(const CachePaths& paths);
Result<CacheClear> ClearCache(const CachePaths& paths, const std::optional<instance::InstanceDir>& running);

enum class FleasionStatus { kOff, kNotChecked, kRunning, kNotRunning, kNeedsSober };

struct FleasionSetup {
    bool enabled = false;
    std::string mode;
    std::int64_t port = 0;
};

struct FleasionReport {
    FleasionStatus status = FleasionStatus::kOff;
    int port = 0;
};

struct FleasionProbe {
    std::chrono::milliseconds timeout{100};
    std::filesystem::path home;
    std::filesystem::path system_flatpak = "/var/lib/flatpak";
};

FleasionSetup FleasionSetupFrom(const ValueLookup& lookup);
FleasionReport CheckFleasion(const FleasionSetup& setup, const runtime::Environment& environment,
                             const FleasionProbe& probe);

enum class RunningState { kNotRunning, kRunning, kUnreachable };

struct RunningProbe {
    RunningState state = RunningState::kNotRunning;
    std::string reason;
};

class RunningNightcap {
public:
    explicit RunningNightcap(std::optional<instance::InstanceDir> dir) : dir_(std::move(dir)) {}
    static RunningNightcap FromEnvironment();

    bool reachable() const { return dir_.has_value(); }
    RunningProbe Probe() const;
    Result<void> Restart(std::chrono::milliseconds timeout, std::stop_token stop = {}) const;
    Result<void> Stop(std::chrono::milliseconds timeout, std::stop_token stop = {}) const;

private:
    std::optional<instance::InstanceDir> dir_;
};

enum class DeviceKind { kOutput, kInput, kGpu };

class AudioDeviceSource {
public:
    virtual ~AudioDeviceSource() = default;
    virtual Result<std::vector<std::string>> Names(DeviceKind kind) = 0;
};

enum class DeviceListStatus { kListed, kUnavailable };
// GPU only: kSameModel and kByName mean the saved GPU isn't listed, yet the game still finds one by its name.
enum class DeviceMark { kNone, kNotFound, kNotUnique, kDeviceNumber, kSameModel, kByName };

struct DeviceOption {
    std::string value;
    std::string label;
    DeviceMark mark = DeviceMark::kNone;
};

// The GPUs the game can render on, as graphics.gpu values with labels.
class GpuSource {
public:
    virtual ~GpuSource() = default;
    virtual Result<std::vector<DeviceOption>> List() = 0;
};

struct DeviceChoices {
    DeviceListStatus status = DeviceListStatus::kListed;
    std::vector<DeviceOption> options;
};

DeviceKind DeviceKindOf(const Setting& setting);
DeviceChoices MakeDeviceChoices(const Setting& setting, const Result<std::vector<std::string>>& devices,
                                std::string_view current);
DeviceChoices MakeGpuChoices(const Setting& setting, const Result<std::vector<DeviceOption>>& gpus,
                             std::string_view current);

struct LogFiles {
    std::filesystem::path folder;
    std::optional<std::filesystem::path> latest;
};

inline constexpr std::size_t kLogTailBytes = 1U << 20;

LogFiles SessionLogs(const std::filesystem::path& logs_root);
Result<std::string> LatestLogTail(const std::filesystem::path& logs_root, std::size_t max_bytes = kLogTailBytes);

}
