// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace nightcap::session {

struct StudioFile {
    // As Studio saved it.
    std::string path;
    // Seconds since the Unix epoch.
    std::int64_t opened = 0;
};

struct StudioGame {
    std::int64_t universe = 0;
    // Seconds since the Unix epoch.
    std::int64_t opened = 0;
};

inline constexpr std::size_t kStudioFileLimit = 30;

// The place files on Studio's start page, newest first, from its preferences; anything unreadable reads as none.
std::vector<StudioFile> ParseStudioFiles(std::string_view plist);
std::vector<StudioFile> ReadStudioFiles(const std::filesystem::path& preferences);
// The published places on that page, the same way.
std::vector<StudioGame> ParseStudioGames(std::string_view plist);
std::vector<StudioGame> ReadStudioGames(const std::filesystem::path& preferences);

}
