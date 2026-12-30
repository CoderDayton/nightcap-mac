// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/types.h>

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include "nightcap/base/result.h"
#include "nightcap/base/fd.h"
#include "nightcap/config/settings.h"

namespace nightcap::session {

bool SameOverlay(const config::OverlaySettings& a, const config::OverlaySettings& b);
bool AnyOverlay(const config::OverlaySettings& settings);
const char* OverlayPositionName(config::OverlayPosition position);
std::string DescribeOverlay(const config::OverlaySettings& settings);

Result<config::OverlaySettings> ReadOverlaySettings(const std::filesystem::path& file);

class OverlayConfigReloader {
public:
    OverlayConfigReloader(std::filesystem::path file, const config::OverlaySettings& launched);

    std::optional<config::OverlaySettings> Reload(const config::OverlaySettings& current, std::string* error = nullptr);

private:
    struct Stamp {
        std::int64_t seconds = 0;
        std::int64_t nanoseconds = 0;
        std::int64_t size = -1;
        std::uint64_t inode = 0;
        friend bool operator==(const Stamp&, const Stamp&) = default;
    };

    static std::optional<Stamp> Take(const std::filesystem::path& file);

    std::filesystem::path file_;
    std::optional<Stamp> stamp_;
    config::OverlaySettings seen_;
};

class FileWatch {
public:
    static Result<std::unique_ptr<FileWatch>> Create(const std::filesystem::path& file);

    int fd() const { return inotify_.get(); }
    bool Drain();

private:
    FileWatch(UniqueFd inotify, std::string name) : inotify_(std::move(inotify)), name_(std::move(name)) {}

    UniqueFd inotify_;
    std::string name_;
};

}
