// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::settings {

enum class ReplacementKind { kCursor, kSound };

struct ReplacementSlot {
    std::string_view id;
    std::string_view label;
    ReplacementKind kind;
    // Roblox's own names for it, under the slot kind's folders.
    std::span<const std::string_view> stock_names;
};

std::span<const ReplacementSlot> ReplacementSlots();
const ReplacementSlot* FindReplacementSlot(std::string_view id);

// The picked file, kept under `store/<slot id>/` with its own name.
std::optional<std::filesystem::path> CurrentReplacement(const std::filesystem::path& store,
                                                        const ReplacementSlot& slot);
// Checks the file by its content (a PNG for cursors; OGG Vorbis, MP3 or WAV
// for sounds) and copies it in place of the slot's current one.
Result<std::filesystem::path> InstallReplacement(const std::filesystem::path& store, const ReplacementSlot& slot,
                                                 const std::filesystem::path& file);
Result<void> RemoveReplacement(const std::filesystem::path& store, const ReplacementSlot& slot);

struct ReplacementOverlay {
    std::filesystem::path guest;
    std::filesystem::path host;
};

// Every client file under `resources` that a picked file stands in for.
// Cursors are left out while `system_cursor` is on.
// Opens every pick in the plan and points it at /proc/self/fd, so the game keeps reading the
// files it started with after Settings replaces or removes them. The files stay open for the
// life of the process; a pick that cannot be opened keeps its path.
std::vector<ReplacementOverlay> HoldReplacementOverlays(std::vector<ReplacementOverlay> plan);
std::vector<ReplacementOverlay> PlanReplacementOverlays(const std::filesystem::path& store,
                                                        const std::filesystem::path& resources, bool system_cursor);

}
