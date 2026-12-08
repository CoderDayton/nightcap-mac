// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::graphics {

inline constexpr std::string_view kCustomFontAssetStem = "NightcapCustomFont";
inline constexpr std::uintmax_t kMaximumCustomFontBytes = 32u << 20;

bool IsFontFileName(const std::filesystem::path& path);
bool IsReplaceableRobloxFont(std::string_view file_name);

std::filesystem::path InstalledCustomFont(const std::filesystem::path& font_dir);
Result<std::filesystem::path> InstallCustomFont(const std::filesystem::path& font,
                                                const std::filesystem::path& font_dir);
Result<void> RemoveCustomFont(const std::filesystem::path& font_dir);

struct CustomFontOverlay {
    std::filesystem::path root;
    std::size_t fonts_linked = 0;
    std::size_t families_rewritten = 0;
};

Result<CustomFontOverlay> BuildCustomFontOverlay(const std::filesystem::path& font,
                                                 const std::filesystem::path& stock_fonts_dir,
                                                 const std::filesystem::path& out_dir);

Result<std::optional<CustomFontOverlay>> PrepareCustomFontOverlay(const std::filesystem::path& font_dir,
                                                                  const std::filesystem::path& stock_fonts_dir,
                                                                  const std::filesystem::path& overlay_root);

}
