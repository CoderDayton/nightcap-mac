// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <utility>

#include "nightcap/base/result.h"
#include "nightcap/instance/instance_lock.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::runtime {

std::filesystem::path RobloxDataRoot(const Paths& paths);
std::filesystem::path RobloxDataLockPath(const Paths& paths);

class RobloxDataLock {
public:
    const std::filesystem::path& path() const { return lock_.path(); }

private:
    explicit RobloxDataLock(instance::InstanceLock lock) : lock_(std::move(lock)) {}
    friend Result<std::optional<RobloxDataLock>> AcquireRobloxDataLock(const std::filesystem::path& lock_file,
                                                                       std::chrono::milliseconds wait);

    instance::InstanceLock lock_;
};

Result<std::optional<RobloxDataLock>> AcquireRobloxDataLock(const std::filesystem::path& lock_file,
                                                            std::chrono::milliseconds wait);

std::uintmax_t RobloxCacheBytes(const std::filesystem::path& roblox_data_root);

Result<std::uintmax_t> ClearRobloxCache(const RobloxDataLock& held, const std::filesystem::path& roblox_data_root);

}
