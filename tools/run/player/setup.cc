// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "player/setup.h"

#include <cstdio>
#include <cstdlib>
#include <utility>

#include "cookie_storage.h"
#include "launch/dialogs.h"
#include "launch/relaunch.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/network/proxy.h"
#include "player/account_switch.h"
#include "player/client_files.h"
#include "player/live.h"
#include "player/scene.h"

namespace nightcap::run {
namespace {

void set_up_sign_in(const Start& start, const config::Settings& settings) {
    install_cookie_storage(start.environment, start.paths);
    darwin::set_local_proxy(network::local_proxy_port(config::EffectiveProxy(settings)).value_or(0));
    if (const char* home = std::getenv("HOME"); home != nullptr && home[0] == '/') {
        restart_on_account_change(std::filesystem::path(home) / "Library/Roblox/LocalStorage/appStorage.json", [] {
            // The new process must read the sign-in the client just saved.
            flush_cookie_storage();
            (void)restart_self();
        });
    }
}

void follow_config(const Start& start, Running& running) {
    auto started = nightcap::session::LiveConfig::Start(
        start.paths.config_file(), running.session->settings, running.session->file_settings,
        [&running](const config::Settings& before, const config::Settings& after) {
            apply_live_settings(before, after, running.performance, *running.game_watch);
        });
    if (started) {
        running.live_config = std::move(*started);
    } else {
        std::fprintf(stderr, "[nightcap] config changes need a restart: %s\n", started.error().message.c_str());
    }
}

}

bool set_up_player(const Start& start, Running& running, const std::filesystem::path& bundle) {
    const Session& session = *running.session;
    darwin::set_relaunch_handler(std::filesystem::absolute(start.executable).string(), keep_relaunch_link);
    set_up_sign_in(start, session.settings);
    darwin::set_exit_observer(on_client_exit);
    if (!start.headless) {
        install_dialogs(start.environment);
        install_desktop_handlers(false);
    }
    if (!prepare_client_files(start.environment, start.paths, session, bundle, start.headless)) return false;
    set_up_scene(session.settings.graphics, bundle);
    running.game_watch = watch_game(session.settings, start.paths, bundle, start.headless);
    follow_config(start, running);
    return true;
}

}
