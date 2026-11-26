// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/launch_controller.h"

#include <QTimer>

#include "bridge/value_convert.h"
#include "nightcap/instance/spawn.h"

namespace nightcap::ui {

LaunchController::LaunchController(std::filesystem::path program, QObject* parent)
    : QObject(parent), program_(std::move(program)) {}

void LaunchController::play(bool vr) {
  if (starting_ || (vr && !vr_missing_.isEmpty())) return;
  error_.clear();
  if (program_.empty()) {
    error_ = tr("Nightcap's game program wasn't found next to Settings");
    emit changed();
    return;
  }
  // Settings inherits the launcher's environment and network, so the game
  // starts the same way it would from the desktop entry.
  instance::LaunchCommand command{program_, {program_.string()}, {}, {}};
  if (vr) command.arguments.emplace_back("--vr");
  if (const Result<void> started = instance::spawn_detached(command); !started) {
    error_ = tr("Nightcap didn't start: %1").arg(ToQString(started.error().message));
    emit changed();
    return;
  }
  starting_ = true;
  const int launch = ++launch_count_;
  emit changed();
  emit launched();
  QTimer::singleShot(settle_, this, [this, launch] {
    if (launch == launch_count_) Settle();
  });
}

void LaunchController::Settle() {
  if (!starting_) return;
  starting_ = false;
  emit changed();
}

void LaunchController::SetVrMissing(const QString& reason) {
  if (reason == vr_missing_) return;
  vr_missing_ = reason;
  emit changed();
}

void LaunchController::dismissError() {
  error_.clear();
  emit changed();
}

}
