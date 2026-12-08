// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/paths.h"

#include <optional>
#include <string_view>
#include <system_error>

namespace nightcap::runtime {
namespace {

namespace fs = std::filesystem;

std::optional<fs::path> absolute_value(const Environment& environment, std::string_view name) {
    const std::optional<std::string> value = environment.Get(name);
    if (!value || value->empty()) return std::nullopt;
    fs::path path(*value);
    if (!path.is_absolute()) return std::nullopt;
    return path;
}

fs::path xdg_root(const Environment& environment, std::string_view name, const fs::path& fallback) {
    return absolute_value(environment, name).value_or(fallback);
}

fs::path nightcap_root(const Environment& environment, std::string_view name, const fs::path& xdg,
                       std::vector<std::string>& ignored) {
    if (const std::optional<fs::path> root = absolute_value(environment, name)) return *root;
    if (environment.HasNonEmpty(name)) ignored.emplace_back(name);
    return xdg / "nightcap";
}

}

Paths Paths::FromEnvironment(const Environment& environment) {
    Paths paths;
    paths.home_ = environment.GetOr("HOME", "/root");
    const fs::path config_home = xdg_root(environment, "XDG_CONFIG_HOME", paths.home_ / ".config");
    const fs::path data_home = xdg_root(environment, "XDG_DATA_HOME", paths.home_ / ".local/share");
    const fs::path cache_home = xdg_root(environment, "XDG_CACHE_HOME", paths.home_ / ".cache");
    const fs::path state_home = xdg_root(environment, "XDG_STATE_HOME", paths.home_ / ".local/state");
    paths.config_root_ = nightcap_root(environment, "NIGHTCAP_CONFIG_ROOT", config_home, paths.ignored_overrides_);
    paths.data_root_ = nightcap_root(environment, "NIGHTCAP_DATA_ROOT", data_home, paths.ignored_overrides_);
    paths.cache_root_ = nightcap_root(environment, "NIGHTCAP_CACHE_ROOT", cache_home, paths.ignored_overrides_);
    paths.state_root_ = nightcap_root(environment, "NIGHTCAP_STATE_ROOT", state_home, paths.ignored_overrides_);
    paths.config_file_0x_ = config_home / "mocktail/config.yaml";
    paths.asset_overlay_dir_ =
        environment.GetOr("NIGHTCAP_ASSET_OVERLAY_DIR", (paths.data_root_ / "asset_overlay").string());
    paths.texture_override_dir_ =
        environment.GetOr("NIGHTCAP_TEXTURE_OVERRIDE_DIR", (paths.config_root_ / "textures").string());
    return paths;
}

Result<void> Paths::EnsureDirectory(const fs::path& path) {
    if (path.empty()) return fail("cannot create a directory with no name");
    std::error_code error;
    fs::create_directories(path, error);
    if (error) return fail(path.string() + ": " + error.message());
    if (!fs::is_directory(path, error)) return fail(path.string() + ": not a directory");
    return {};
}

}
