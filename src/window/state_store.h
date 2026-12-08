// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "nightcap/base/result.h"

namespace nightcap::window {

struct PixelSize {
    int width = 0;
    int height = 0;
    bool operator==(const PixelSize&) const = default;
};

struct ScreenPoint {
    int x = 0;
    int y = 0;
    bool operator==(const ScreenPoint&) const = default;
};

inline constexpr PixelSize kSmallestWindow{160, 120};

enum class WindowMode : std::uint8_t { kWindowed, kMaximized, kFullscreen };

struct WindowPlacement {
    PixelSize size{1280, 720};
    std::optional<ScreenPoint> position;
    WindowMode mode = WindowMode::kWindowed;
    std::optional<PixelSize> sized_for;

    bool operator==(const WindowPlacement&) const = default;
};

bool SavedSizeFits(const WindowPlacement& placement, PixelSize configured);

enum class LaunchLayout : std::uint8_t { kAsCreated, kCreateFullscreen, kMaximizeOnceSized };

LaunchLayout LaunchLayoutFor(const WindowPlacement& placement);

std::string EncodePlacement(const WindowPlacement& placement);
Result<WindowPlacement> DecodePlacement(std::string_view text);

Result<std::optional<WindowPlacement>> LoadPlacement(const std::filesystem::path& path);
Result<void> StorePlacement(const std::filesystem::path& path, const WindowPlacement& placement);

class PlacementSaver final {
public:
    explicit PlacementSaver(std::filesystem::path path);
    ~PlacementSaver();
    PlacementSaver(const PlacementSaver&) = delete;
    PlacementSaver& operator=(const PlacementSaver&) = delete;

    void Queue(const WindowPlacement& placement);
    Result<void> Drain();
    std::optional<Error> TakeError();
    std::uint64_t write_count() const;

private:
    void Work(std::stop_token stop);

    const std::filesystem::path path_;
    mutable std::mutex guard_;
    std::condition_variable_any progress_;
    std::optional<WindowPlacement> pending_;
    std::uint64_t queued_ = 0;
    std::uint64_t settled_ = 0;
    std::uint64_t written_ = 0;
    std::optional<Error> latest_error_;
    std::optional<Error> unseen_error_;
    bool swept_ = false;
    std::jthread worker_;
};

}
