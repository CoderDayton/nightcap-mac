// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_FILE_LOCK_H_
#define NIGHTCAP_UPDATE_FILE_LOCK_H_

#include <chrono>
#include <functional>
#include <optional>

#include "update/io/util.h"

namespace nightcap::update {

class FileLock {
public:
    FileLock() = default;
    ~FileLock();
    FileLock(FileLock&& other) noexcept;
    FileLock& operator=(FileLock&& other) noexcept;
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;

    bool held() const { return fd_ >= 0; }

private:
    friend Result<std::optional<FileLock>> AcquireFileLock(const Path&, std::chrono::milliseconds,
                                                           const std::function<void()>&);
    int fd_ = -1;
};

Result<std::optional<FileLock>> AcquireFileLock(const Path& file, std::chrono::milliseconds wait,
                                                const std::function<void()>& on_busy = {});

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_FILE_LOCK_H_
