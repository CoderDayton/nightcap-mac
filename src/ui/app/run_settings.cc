// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QElapsedTimer>

#include <cstdio>
#include <utility>

#include "app/identity.h"
#include "app/run.h"
#include "app/settings_app.h"
#include "app/single_instance.h"
#include "bridge/backend.h"
#include "nightcap/runtime/env.h"

namespace nightcap::ui {

int RunLauncher(const Arguments& arguments, int& argc, char** argv) {
  QElapsedTimer started;
  started.start();
  const runtime::ProcessEnvironment environment;
  BackendOptions options = BackendOptions::FromEnvironment(environment);
  SingleInstance instance(SingleInstance::SocketFor(environment, options.config_root));
  const std::string_view page = arguments.page == StartPage::kHome ? "home" : "settings";
  if (instance.Claim(environment.GetOr("XDG_ACTIVATION_TOKEN", ""), page) == SingleInstance::Role::kSecond) return 0;

  ChooseRenderer();
  ChoosePlatformTheme();
  // Plasma gives the system file picker only to a QApplication.
  QApplication application(argc, argv);
  ApplyIdentity(application);
  Backend backend(std::move(options));
  SettingsApp settings(&backend);
  if (!settings.Load(arguments.page == StartPage::kHome ? QStringLiteral("home") : QStringLiteral("settings"))) {
    std::fprintf(stderr, "[launcher] cannot load the launcher window\n");
    return kExitFailed;
  }
  QObject::connect(&instance, &SingleInstance::raiseRequested, &application,
                   [&settings](const QString& token, const QString& asked) { settings.Raise(token, asked); });
  instance.Watch();
  ReportFirstFrame(settings.window(), started);
  return QCoreApplication::exec();
}

}
