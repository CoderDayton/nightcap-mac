// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QElapsedTimer>

#include <cstdio>
#include <utility>

#include "app/after_play.h"
#include "app/identity.h"
#include "app/run.h"
#include "app/settings_app.h"
#include "app/single_instance.h"
#include "bridge/backend.h"
#include "nightcap/config/load.h"
#include "nightcap/instance/instance_dir.h"
#include "nightcap/instance/running_game.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::ui {

int RunLauncher(const Arguments& arguments, int& argc, char** argv) {
    QElapsedTimer started;
    started.start();
    // Left behind by a launcher that closed for the game: nothing loads until the game is gone.
    if (arguments.after_game) {
        const std::optional<instance::InstanceDir> game = instance::InstanceDir::from_environment();
        if (!game) return kExitFailed;
        instance::wait_for_game_end(*game, instance::kGameEndPoll, instance::kGameEndQuietPolls);
    }
    const runtime::ProcessEnvironment environment;
    BackendOptions options = BackendOptions::FromEnvironment(environment);
    // The game started from here gets the join as arguments, not this.
    ::unsetenv(runtime::kPendingJoinVariable);
    SingleInstance instance(SingleInstance::SocketFor(environment, options.config_root));
    const std::string_view page = arguments.page == StartPage::kHome ? "home" : "settings";
    if (instance.Claim(environment.GetOr("XDG_ACTIVATION_TOKEN", ""), page,
                       runtime::EncodePendingJoin(options.pending_join)) == SingleInstance::Role::kSecond) {
        return 0;
    }

    ChoosePlatformTheme();
    // Plasma gives the system file picker only to a QApplication.
    QApplication application(argc, argv);
    ApplyIdentity(application);
    // Qt fixes the renderer before the first window, so the config is read ahead of the backend for it.
    options.gpu_failed = !ChooseRenderer(config::LauncherUsesGpu(
        config::Load(environment, runtime::Paths::FromEnvironment(environment).config_file()).settings.launcher));
    Backend backend(std::move(options));
    SettingsApp settings(&backend);
    if (!settings.Load(arguments.page == StartPage::kHome ? QStringLiteral("home") : QStringLiteral("settings"))) {
        std::fprintf(stderr, "[launcher] cannot load the launcher window\n");
        return kExitFailed;
    }
    QObject::connect(&instance, &SingleInstance::raiseRequested, &application,
                     [&settings](const QString& token, const QString& asked) { settings.Raise(token, asked); });
    QObject::connect(&instance, &SingleInstance::joinRequested, &backend, [&backend](const QStringList& join) {
        std::vector<std::string> start;
        for (const QString& argument : join) start.push_back(argument.toStdString());
        backend.SetPendingJoin(std::move(start));
    });
    AfterPlay after_play(&backend, &settings);
    instance.Watch();
    ReportFirstFrame(settings.window(), started);
    return QCoreApplication::exec();
}

}
