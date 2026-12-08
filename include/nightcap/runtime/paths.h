// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/runtime/env.h"

namespace nightcap::runtime {

class Paths {
public:
    using Path = std::filesystem::path;

    static Paths FromEnvironment(const Environment& environment);
    static Result<void> EnsureDirectory(const Path& path);

    const Path& home() const { return home_; }
    const Path& config_root() const { return config_root_; }
    const Path& data_root() const { return data_root_; }
    const Path& cache_root() const { return cache_root_; }
    const Path& state_root() const { return state_root_; }
    const Path& asset_overlay_dir() const { return asset_overlay_dir_; }
    const Path& texture_override_dir() const { return texture_override_dir_; }
    const Path& config_file_0x() const { return config_file_0x_; }
    const std::vector<std::string>& ignored_overrides() const { return ignored_overrides_; }

    Path config_file() const { return config_root_ / "config.yaml"; }
    Path logs_root() const { return state_root_ / "logs"; }
    Path cookie_file() const { return data_root_ / "auth/roblox.cookie"; }
    Path cookie_jar_file() const { return data_root_ / "auth/roblox.cookies.json"; }
    Path sky_library_dir() const { return data_root_ / "skies"; }
    Path custom_font_dir() const { return data_root_ / "custom_font"; }
    Path custom_font_overlay_dir() const { return data_root_ / "custom_font_overlay"; }
    Path replacements_dir() const { return data_root_ / "replacements"; }

private:
    Path home_;
    Path config_root_;
    Path data_root_;
    Path cache_root_;
    Path state_root_;
    Path asset_overlay_dir_;
    Path texture_override_dir_;
    Path config_file_0x_;
    std::vector<std::string> ignored_overrides_;
};

}
