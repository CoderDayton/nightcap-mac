// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_ROBLOX_CACHE_H_
#define NIGHTCAP_RUNTIME_ROBLOX_CACHE_H_

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>

#include "nightcap/base/result.h"
#include "nightcap/instance/instance_lock.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::runtime {

struct RobloxCacheClear {
  std::uintmax_t bytes = 0;
  std::string error;
  explicit operator bool() const { return error.empty(); }
};

// The client's own data folder, ~/Library/Roblox: the downloaded assets
// (rbx-storage and its index) beside its settings and sign-in.
std::filesystem::path RobloxDataRoot(const Paths& paths);

std::uintmax_t RobloxCacheBytes(const std::filesystem::path& data_root);

// Removes the downloaded assets only. Links are never followed.
RobloxCacheClear ClearRobloxCache(const std::filesystem::path& data_root);

// Held by a session while the client runs, and by a clear.
std::filesystem::path RobloxDataLockPath(const Paths& paths);

Result<instance::InstanceLock> AcquireRobloxDataLock(const std::filesystem::path& lock,
                                                     std::chrono::milliseconds wait);

}

#endif
