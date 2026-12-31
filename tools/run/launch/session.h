// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <optional>
#include <string>

#include "nightcap/base/result.h"
#include "nightcap/config/settings.h"
#include "nightcap/diagnostics/session_log.h"
#include "nightcap/diagnostics/support_bundle.h"
#include "nightcap/instance/channel.h"
#include "nightcap/instance/instance_dir.h"
#include "nightcap/instance/instance_lock.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"
#include "nightcap/runtime/roblox_cache.h"

namespace nightcap::run {

struct Session {
    instance::InstanceLock lock;
    // Keeps Settings from clearing the client's cache under it.
    // The game's alone; Studio runs beside it without one.
    std::optional<runtime::RobloxDataLock> data_lock;
    diagnostics::SessionLog log;
    // Let go once the channel has stopped, for a copy of Studio that waits to take over.
    std::optional<instance::InstanceLock> front;
    config::Settings settings;
    // What config.yaml itself said at launch, without the environment's overrides.
    config::Settings file_settings;
    std::shared_ptr<instance::Channel> channel;
    std::optional<diagnostics::SupportWatch> support_watch;
    bool vr = false;
};

Result<instance::InstanceDir> instance_dir_for(const runtime::Paths& paths);
bool game_running(const runtime::Paths& paths);

// Config, instance lock, network setup and session log, in that order, so a
// second launch hands its link over without touching files the running one
// uses, and leaves no log behind. Returns nothing when the launch must stop.
// `link` is the place file or sign-in link to open when `studio` is set; `experience` names a published place, if asked.
std::optional<Session> start_session(const runtime::Environment& environment, const runtime::Paths& paths,
                                     bool* headless, const std::string& link, bool* forwarded, bool studio,
                                     const std::string& experience);

}
