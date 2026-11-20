// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/updates_controller.h"

#include "bridge/value_convert.h"

namespace nightcap::ui {

UpdatesController::UpdatesController(std::filesystem::path data_root, std::optional<std::filesystem::path> updater,
                                     Worker* worker, QObject* parent)
    : QObject(parent), data_root_(std::move(data_root)), updater_(std::move(updater)), worker_(worker) {}

QString UpdatesController::installed() const {
  if (!read_error_.isEmpty()) return tr("Unknown: %1").arg(read_error_);
  if (!state_) return tr("Reading…");
  if (!state_->installed) return tr("Not installed yet");
  return tr("Roblox %1").arg(ToQString(state_->installed->version_name));
}

QString UpdatesController::Describe(const std::optional<settings::RobloxBuild>& installed,
                                    const settings::RobloxBuild& latest) {
  const QString name = ToQString(latest.version_name);
  if (installed && installed->client_version == latest.client_version) {
    return tr("Roblox %1 is the newest build").arg(name);
  }
  return tr("Roblox %1 is out. Nightcap installs it the next time it starts, if updates are on").arg(name);
}

void UpdatesController::load() {
  if (loading_) return;
  loading_ = true;
  worker_->Run(
      this, [root = data_root_](std::stop_token) { return settings::ReadRobloxUpdates(root); },
      [this](Result<settings::RobloxUpdates> read) {
        loading_ = false;
        if (read) {
          state_ = std::move(*read);
          read_error_.clear();
        } else {
          read_error_ = ToQString(read.error().message);
        }
        emit changed();
      },
      OnQuit::kCancel);
}

void UpdatesController::check() {
  if (!canCheck()) return;
  checking_ = true;
  message_.clear();
  error_.clear();
  emit changed();
  worker_->Run(
      this, [updater = *updater_](std::stop_token stop) { return settings::CheckLatestRoblox(updater, stop); },
      [this](Result<settings::RobloxBuild> latest) {
        checking_ = false;
        if (latest) {
          message_ = Describe(state_ ? state_->installed : std::nullopt, *latest);
        } else {
          error_ = tr("Cannot check for a new Roblox: %1").arg(ToQString(latest.error().message));
        }
        emit changed();
      },
      OnQuit::kCancel);
}

void UpdatesController::dismiss() {
  message_.clear();
  error_.clear();
  emit changed();
}

}
