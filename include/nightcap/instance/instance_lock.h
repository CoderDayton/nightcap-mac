// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <filesystem>
#include <utility>

#include "nightcap/base/result.h"
#include "nightcap/base/fd.h"

namespace nightcap::instance {

class InstanceLock {
public:
    static Result<InstanceLock> acquire(const std::filesystem::path& file);
    static Result<InstanceLock> acquire_within(const std::filesystem::path& file, std::chrono::milliseconds wait);

    // The lock another process handed to this one: held until every process with it has closed it.
    static Result<InstanceLock> adopt(const std::filesystem::path& file, int descriptor);

    InstanceLock(InstanceLock&&) noexcept = default;
    InstanceLock& operator=(InstanceLock&&) noexcept = default;
    InstanceLock(const InstanceLock&) = delete;
    InstanceLock& operator=(const InstanceLock&) = delete;

    bool owned() const { return descriptor_.get() >= 0; }
    int descriptor() const { return descriptor_.get(); }
    const std::filesystem::path& path() const { return path_; }

private:
    InstanceLock(std::filesystem::path path, UniqueFd descriptor)
        : path_(std::move(path)), descriptor_(std::move(descriptor)) {}

    std::filesystem::path path_;
    UniqueFd descriptor_;
};

Result<bool> lock_held(const std::filesystem::path& file);

}
