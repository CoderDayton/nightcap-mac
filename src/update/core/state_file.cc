// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/core/state_file.h"

#include "update/io/atomic_file.h"
#include "update/io/file_lock.h"

namespace nightcap::update {

nlohmann::json LoadStateOrEmpty(const Path& path) {
    auto loaded = ReadJsonIfExists(path, kStateFileLimit);
    if (!loaded || !loaded->has_value()) return nlohmann::json::object();
    return std::move(**loaded);
}

Result<void> UpdateState(const Path& path, const std::function<void(nlohmann::json&)>& change) {
    // The launcher and a running update both rewrite this file; without one lock a write is lost.
    NIGHTCAP_TRY(lock, AcquireFileLock(path.string() + ".lock", std::chrono::seconds(10)));
    nlohmann::json state = LoadStateOrEmpty(path);
    state["schema_version"] = 1;
    change(state);
    AtomicWriteOptions options;
    options.mode = 0600;
    return WriteFileAtomic(path, DumpJson(state), options);
}

}  // namespace nightcap::update
