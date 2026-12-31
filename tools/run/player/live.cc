// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "player/live.h"

#include <chrono>
#include <cstdio>
#include <string>
#include <utility>

#include "launch/relaunch.h"
#include "launch/trust.h"
#include "nightcap/config/load.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/graphics/pacing.h"
#include "nightcap/metal/layer.h"
#include "nightcap/session/join_log.h"

namespace nightcap::run {
namespace {

nightcap::session::JoinLog g_join_log;

}

void note_opened_link(std::string_view origin) { g_join_log.NoteLink(origin, std::chrono::steady_clock::now()); }

void apply_live_settings(const nightcap::config::Settings& before, const nightcap::config::Settings& after,
                         nightcap::perf::LaunchPerformance& performance, nightcap::session::GameWatch& watch) {
    if (after.input.system_cursor != before.input.system_cursor) {
        nightcap::darwin::appkit::set_system_cursors(after.input.system_cursor);
        std::fprintf(stderr, "[input] system cursor %s\n", after.input.system_cursor ? "on" : "off");
    }
    if (after.input.anti_afk != before.input.anti_afk) {
        nightcap::darwin::appkit::set_anti_afk(after.input.anti_afk);
        std::fprintf(stderr, "[input] anti-AFK %s\n", after.input.anti_afk ? "on" : "off");
    }
    if (after.input.controller_deadzone != before.input.controller_deadzone) {
        nightcap::darwin::set_stick_deadzone(after.input.controller_deadzone / 100.0);
        std::fprintf(stderr, "[gamepad] stick deadzone %d%%\n", after.input.controller_deadzone);
    }
    if (after.performance.memory_limit_mb != before.performance.memory_limit_mb) {
        performance.SetMemoryLimit(after.performance.memory_limit_mb);
    }
    const nightcap::config::GraphicsSettings& graphics = after.graphics;
    // The upscaler and anti-aliasing in `after` are the launch's: they apply only then.
    if (nightcap::config::EffectiveSharpness(graphics) != nightcap::config::EffectiveSharpness(before.graphics)) {
        nightcap::darwin::set_metal_scene_sharpness(nightcap::config::EffectiveSharpness(graphics));
    }
    if (after.window.title != before.window.title) nightcap::darwin::appkit::set_game_title(after.window.title);
    watch.Apply(before, after);
}

std::unique_ptr<nightcap::session::GameWatch> watch_game(const nightcap::config::Settings& settings,
                                                         const nightcap::runtime::Paths& paths,
                                                         const std::filesystem::path& bundle, bool headless) {
    nightcap::session::GameWatchOptions options;
    options.settings = settings;
    options.config_file = paths.config_file();
    options.state_root = paths.state_root();
    options.cache_root = paths.cache_root();
    options.log_folder = paths.home() / "Library/Logs/Roblox";
    options.font_folder = bundle / "Contents/Resources/content/fonts";
    options.overlays = !headless;
    options.http = http_options(settings, paths);
    options.joins = &g_join_log;
    options.hooks.open_link = [](std::string link) { nightcap::darwin::open_link_in_app(std::move(link), "fallback"); };
    options.hooks.in_game = nightcap::darwin::appkit::set_game_session_active;
    options.hooks.playing = [] {
        // Frame reports then cover play alone, not the load into the game.
        nightcap::metal::RestartFrameReport();
        nightcap::graphics::pacing::RestartWindow();
    };
    options.hooks.close_after_leaving = quit_app;
    options.hooks.observe_datagrams = nightcap::darwin::set_datagram_observer;
    return nightcap::session::GameWatch::Start(std::move(options));
}

}
