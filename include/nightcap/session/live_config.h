// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/config/load.h"
#include "nightcap/config/settings.h"
#include "nightcap/runtime/env.h"

namespace nightcap::session {

bool FollowsLive(std::string_view key);
bool SameLive(const config::Settings& a, const config::Settings& b);

// `current` with each live setting that `read` changed from `seen`, the file's
// last reading. A key in `rejected` keeps its value: the file got it wrong.
config::Settings FollowLive(config::Settings current, const config::Settings& seen, const config::Settings& read,
                            const std::vector<std::string>& rejected);

// config.yaml read once at launch: `loaded` with the environment's overrides, `file` with only the file's own
// values, for LiveConfig to tell later saves from what the game started with.
struct LaunchConfig {
    config::LoadResult loaded;
    config::Settings file;
};
LaunchConfig LoadAtLaunch(const runtime::Environment& environment, const std::filesystem::path& path);

// Follows config.yaml on its own thread and calls `apply` once the live settings change, starting with any
// change saved since `file` was read.
class LiveConfig {
public:
    using Apply = std::function<void(const config::Settings& before, const config::Settings& after)>;

    static Result<std::unique_ptr<LiveConfig>> Start(std::filesystem::path path, const config::Settings& launched,
                                                     const config::Settings& file, Apply apply);
    ~LiveConfig();
    LiveConfig(const LiveConfig&) = delete;
    LiveConfig& operator=(const LiveConfig&) = delete;

    struct State;

private:
    explicit LiveConfig(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

}
