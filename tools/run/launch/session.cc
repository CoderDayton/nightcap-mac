// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/session.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <utility>

#include "launch/client_flags.h"
#include "launch/links.h"
#include "launch/relaunch.h"
#include "launch/screen.h"
#include "launch/trust.h"
#include "nightcap/config/bootstrap.h"
#include "nightcap/config/load.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/desktop/dialog.h"
#include "nightcap/graphics/present_mode_policy.h"
#include "nightcap/instance/launch_link.h"
#include "nightcap/network/proxy.h"
#ifdef NIGHTCAP_HAS_NETWORK_GIO
#include "nightcap/network/system_proxy.h"
#endif
#include "nightcap/session/game_watch.h"
#include "nightcap/session/live_config.h"
#include "studio/client_files.h"
#include "studio/instances.h"

namespace nightcap::run {

nightcap::Result<nightcap::instance::InstanceDir> instance_dir_for(const nightcap::runtime::Paths& paths) {
    if (auto inherited = nightcap::instance::InstanceDir::from_environment()) return std::move(*inherited);
    auto dir = nightcap::instance::InstanceDir::for_this_install();
    if (dir) return dir;
    std::fprintf(stderr, "[nightcap] using the state folder for the instance lock: %s\n", dir.error().message.c_str());
    (void)nightcap::runtime::Paths::EnsureDirectory(paths.state_root());
    return nightcap::instance::InstanceDir::at(paths.state_root() / "instance");
}

bool game_running(const nightcap::runtime::Paths& paths) {
    const auto dir = instance_dir_for(paths);
    if (!dir) return false;
    const nightcap::Result<bool> held = nightcap::instance::lock_held(dir->lock_path());
    return held && *held;
}

std::optional<Session> start_session(const nightcap::runtime::Environment& environment,
                                     const nightcap::runtime::Paths& paths, bool* headless, const std::string& link,
                                     bool* forwarded, bool studio, const std::string& experience) {
    const auto say = [&](const std::string& message) {
        std::fprintf(stderr, "nightcap: %s\n", message.c_str());
        if (studio) show_studio_failure(environment, *headless, message);
    };
    const nightcap::config::BootstrapResult bootstrapped =
        nightcap::config::EnsureConfigFile(paths.config_file(), paths.config_file_0x());
    if (!bootstrapped) {
        say(paths.config_file().string() + ": " + bootstrapped.error);
        return std::nullopt;
    }
    nightcap::session::LaunchConfig launch = nightcap::session::LoadAtLaunch(environment, paths.config_file());
    const nightcap::config::LoadResult& config = launch.loaded;
    if (!config) {
        say(paths.config_file().string() + ": " + config.error);
        return std::nullopt;
    }
    nightcap::config::Settings settings = config.settings;
    // The saved settings are the Player's; Studio keeps only how to connect and where sign-ins live.
    if (studio) {
        settings = {};
        settings.network = config.settings.network;
        settings.auth = config.settings.auth;
        settings.studio = config.settings.studio;
        settings.window.high_dpi = true;
    }

    // The updater's test launch runs beside the user's session, on its own lock.
    (void)nightcap::runtime::Paths::EnsureDirectory(paths.state_root());
    const bool canary = nightcap::runtime::enabled(environment, "NIGHTCAP_ISOLATED_CANARY");
    // Studio runs beside the Player, on its own lock, and never takes the Player's links.
    const auto dir = canary   ? nightcap::instance::InstanceDir::at(paths.state_root() / "canary")
                     : studio ? nightcap::instance::InstanceDir::at(paths.state_root() / "studio")
                              : instance_dir_for(paths);
    if (!dir) {
        say(dir.error().message);
        return std::nullopt;
    }
    const bool hands_item = studio && !canary && !link.empty();
    // A cache clear holds Studio's lock for as long as it runs.
    constexpr std::chrono::seconds kCacheClear{5};
    auto lock = nightcap::instance::InstanceLock::acquire_within(dir->lock_path(), std::chrono::seconds(0));
    if (lock && !lock->owned() && !experience.empty()) {
        lock = nightcap::instance::InstanceLock::acquire_within(dir->lock_path(), std::chrono::seconds(1));
        if (lock && !lock->owned() && nightcap::instance::describe(*dir)) {
            if (const auto sent = nightcap::instance::send_link(*dir, experience, kCacheClear); !sent) {
                say("Could not ask the open Studio for another window: " + sent.error().message);
                return std::nullopt;
            }
            std::fputs("nightcap: asked the running Studio to open the place\n", stderr);
            *forwarded = true;
            return std::nullopt;
        }
        if (lock && !lock->owned())
            lock = nightcap::instance::InstanceLock::acquire_within(dir->lock_path(), kCacheClear);
    } else if (lock && !lock->owned() && studio && !canary && !hands_item) {
        // Until it's open: Studio may still be starting, or closing for a restart that this launch is.
        const std::string click = environment.GetOr("XDG_ACTIVATION_TOKEN", "");
        const auto until = std::chrono::steady_clock::now() + kCacheClear;
        while (lock && !lock->owned() && std::chrono::steady_clock::now() < until) {
            if (nightcap::instance::request_raise(*dir, click)) {
                std::fputs("nightcap: Studio is already open; brought its window to the front\n", stderr);
                *forwarded = true;
                return std::nullopt;
            }
            lock = nightcap::instance::InstanceLock::acquire_within(dir->lock_path(), std::chrono::milliseconds(250));
        }
        if (lock && !lock->owned() && nightcap::instance::describe(*dir)) {
            say("Studio is already open, but it isn't responding. Wait for it, or close it and open Studio again.");
            return std::nullopt;
        }
    }
    if (lock && !lock->owned() && hands_item) {
        const bool sign_in = nightcap::instance::is_studio_sign_in_link(link);
        if ((sign_in ? nightcap::instance::send_link : nightcap::instance::send_place)(*dir, link, kCacheClear)) {
            std::fprintf(stderr, "nightcap: handed the %s to the running Studio\n", sign_in ? "sign-in" : "place");
            *forwarded = true;
            return std::nullopt;
        }
        lock = nightcap::instance::InstanceLock::acquire_within(dir->lock_path(), kCacheClear);
    }
    if (!lock) {
        say(lock.error().message);
        return std::nullopt;
    }
    if (!lock->owned() && !link.empty() && !canary && !studio) {
        const nightcap::Result<void> sent = nightcap::instance::send_link(*dir, link);
        if (!sent) {
            std::fprintf(stderr, "nightcap: could not hand the link to the running Nightcap: %s\n",
                         sent.error().message.c_str());
            return std::nullopt;
        }
        std::fputs("nightcap: handed the link to the running Nightcap\n", stderr);
        *forwarded = true;
        return std::nullopt;
    }
    if (!lock->owned()) {
        say(studio ? "Another Studio is still open, or its cache is being cleared." : "Nightcap is already running");
        return std::nullopt;
    }

    if (!prepare_trust(environment, paths, settings)) return std::nullopt;
#ifdef NIGHTCAP_HAS_NETWORK_GIO
    if (settings.network.use_system_proxy && !nightcap::config::EffectiveProxy(settings)) {
        const auto system = nightcap::network::resolve_system_proxy();
        if (!system) {
            std::fprintf(stderr, "[nightcap] system proxy: %s; connecting directly\n", system.error().message.c_str());
        } else if (const auto& proxy = *system) {
            settings.network.proxy_host = proxy->host;
            settings.network.proxy_port = std::to_string(proxy->port);
            settings.network.proxy_scheme = std::string(nightcap::network::scheme_name(proxy->scheme));
            settings.network.use_system_proxy = false;
            std::fprintf(stderr, "[nightcap] system proxy: %s\n", nightcap::network::proxy_url(*proxy).c_str());
        }
    }
#endif
    std::string error;
    if (!nightcap::config::ExportEnvironment(settings, &error)) {
        std::fprintf(stderr, "nightcap: %s\n", error.c_str());
        return std::nullopt;
    }
    // The VRR limit always waits for the screen, so frames can't tear past it.
    const bool vrr_fifo = settings.graphics.frame_rate_limit.mode == nightcap::config::FrameRateLimit::Mode::kVrr &&
                          any_screen_can_do_vrr();
    nightcap::graphics::SetPresentModePolicy(nightcap::graphics::ResolvePresentModePolicy(
        vrr_fifo ? nightcap::config::PresentMode::kFifo : settings.graphics.present_mode, settings.graphics.vsync));
    *headless = *headless || settings.runtime.headless;
    nightcap::run::choose_renderer(environment, settings.graphics.renderer);
    setenv(nightcap::instance::kInstanceDirVariable, dir->path().c_str(), 1);

    // A new Studio can't finish an old sign-in, and quits at once if it has the old one's process ID, as in a sandbox.
    const bool opens_link = !link.empty() && !(studio && nightcap::instance::is_studio_sign_in_link(link));
    std::shared_ptr<nightcap::instance::Channel> channel;
    std::optional<nightcap::instance::InstanceLock> front;
    if (studio && !canary) {
        nightcap::instance::remove_old_sign_ins(*dir);
        // A Studio that is closing may let go of its own lock just before this one.
        auto taken = nightcap::instance::InstanceLock::acquire_within(studio_front_path(*dir), std::chrono::seconds(1));
        if (taken) front = std::move(*taken);
    }
    if (!canary) {
        nightcap::instance::ChannelOptions channel_options;
        if (studio) channel_options = studio_channel_options();
        channel_options.on_quit = quit_app;
        channel_options.on_restart = restart_self;
        if (!studio) channel_options.on_show_location = nightcap::session::GameWatch::ShowServerLocation;
        auto started = nightcap::instance::Channel::start(*dir, std::move(channel_options),
                                                          opens_link ? std::optional<std::string>(link) : std::nullopt);
        if (started) {
            channel = std::move(*started);
            take_links_from(channel);
        } else {
            std::fprintf(stderr, "[nightcap] links opened later will not reach this session: %s\n",
                         started.error().message.c_str());
        }
    }
    if (!channel && opens_link) queue_launch_link(link);

    const std::filesystem::path data_lock_path = nightcap::runtime::RobloxDataLockPath(paths);
    nightcap::Result<std::optional<nightcap::runtime::RobloxDataLock>> data_lock{std::nullopt};
    if (!studio) {
        data_lock = nightcap::runtime::AcquireRobloxDataLock(data_lock_path, std::chrono::milliseconds(0));
        if (data_lock && !data_lock->has_value()) {
            std::fputs("[nightcap] waiting for the Roblox cache clear to finish\n", stderr);
            data_lock = nightcap::runtime::AcquireRobloxDataLock(data_lock_path, std::chrono::seconds(30));
        }
    }
    if (!studio && (!data_lock || !data_lock->has_value())) {
        std::fprintf(stderr, "nightcap: Roblox data is in use%s\n",
                     data_lock ? " by another Nightcap or a cache clear" : (": " + data_lock.error().message).c_str());
        (void)nightcap::desktop::ShowFailureDialog(environment,
                                                   "Nightcap could not start because another Nightcap is using its "
                                                   "Roblox data, or its cache is being cleared.");
        return std::nullopt;
    }

    const bool opengl_by_flag = !studio && !*headless && nightcap::run::follow_opengl_flag(environment, paths);
    nightcap::diagnostics::SessionLogOptions log_options{self_program()};
    // Studio's are apart, so its sessions never push the Player's out.
    if (studio) log_options.logs_root = paths.state_root() / "studio" / "logs";
    log_options.outlives_us = studio;
    auto log = nightcap::diagnostics::SessionLog::Start(environment, paths, log_options);
    if (opengl_by_flag) std::fputs("[nightcap] FFlagDebugGraphicsPreferOpenGL is on: drawing with OpenGL\n", stderr);
    if (!*headless) nightcap::run::fall_back_to_opengl(environment);
    if (log) {
        const char* graphics = *headless ? "headless" : nightcap::darwin::metal_offered() ? "metal" : "opengl";
        std::fputs(log.Header(environment, paths, graphics).c_str(), stdout);
        std::fflush(stdout);
    } else if (log.attempted()) {
        std::fprintf(stderr, "[nightcap] no session log: %s\n", log.error().c_str());
    }
    if (!bootstrapped.warning.empty()) std::fprintf(stderr, "[nightcap] config: %s\n", bootstrapped.warning.c_str());
    if (bootstrapped.imported) {
        std::fprintf(stderr, "[nightcap] config: copied %s to %s\n", paths.config_file_0x().c_str(),
                     paths.config_file().c_str());
    }
    for (const nightcap::config::IgnoredKey& ignored : config.ignored) {
        std::fprintf(stderr, "[nightcap] config: %s%s\n", ignored.reason.c_str(),
                     ignored.retired ? "; the next Settings save removes it" : "");
    }
    return Session{std::move(*lock),    std::move(*data_lock),  std::move(log),     std::move(front),
                   std::move(settings), std::move(launch.file), std::move(channel), {}};
}

}
