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

int RunSettings(int& argc, char** argv) {
  QElapsedTimer started;
  started.start();
  const runtime::ProcessEnvironment environment;
  BackendOptions options = BackendOptions::FromEnvironment(environment);
  SingleInstance instance(SingleInstance::SocketFor(environment, options.config_root));
  if (instance.Claim(environment.GetOr("XDG_ACTIVATION_TOKEN", "")) == SingleInstance::Role::kSecond) return 0;

  ChooseRenderer();
  ChoosePlatformTheme();
  // Plasma gives the system file picker only to a QApplication.
  QApplication application(argc, argv);
  ApplyIdentity(application);
  Backend backend(std::move(options));
  SettingsApp settings(&backend);
  if (!settings.Load()) {
    std::fprintf(stderr, "[settings] cannot load the Settings window\n");
    return kExitFailed;
  }
  QObject::connect(&instance, &SingleInstance::raiseRequested, &application,
                   [&settings](const QString& token) { settings.Raise(token); });
  instance.Watch();
  ReportFirstFrame(settings.window(), started);
  return QCoreApplication::exec();
}

}
