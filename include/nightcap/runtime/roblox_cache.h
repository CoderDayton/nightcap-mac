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
// The client's temporary directory. It keeps its downloaded assets there, in RobloxTemporaryRoot() / "Roblox", so it is
// on disk rather than in /tmp, which is often memory and is lost on a reboot.
std::filesystem::path RobloxTemporaryRoot(const Paths& paths);
// Studio's, apart from the Player's.
std::filesystem::path StudioTemporaryRoot(const Paths& paths);
// The Mac home Studio keeps its Library and Documents in, so the Player's are never its own.
std::filesystem::path StudioHome(const Paths& paths);
// Studio can't load plugins through a symlinked path (/home on Fedora Atomic), so resolve it first.
std::filesystem::path ResolvedStudioHome(const Paths& paths);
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

// Every start of the client leaves an empty ContentProvider_<pid> folder behind. Call it before the client starts, while
// holding the lock of the only app that uses the folder.
void RemoveEmptyContentProviders(const std::filesystem::path& roblox_data_root);

}
