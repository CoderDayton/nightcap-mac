// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/studio_controller.h"

#include <chrono>
#include <utility>

#include "bridge/launch_controller.h"
#include "bridge/value_convert.h"
#include "nightcap/settings/roblox_updates.h"

namespace nightcap::ui {

StudioController::StudioController(std::filesystem::path store, std::optional<std::filesystem::path> updater,
                                   std::filesystem::path game_program, Worker* worker, QObject* parent)
    : QObject(parent),
      store_(std::move(store)),
      updater_(std::move(updater)),
      worker_(worker),
      job_(new UpdaterJob(this)),
      launch_(new LaunchController(std::move(game_program), this)) {
    connect(job_, &UpdaterJob::changed, this, &StudioController::changed);
    connect(job_, &UpdaterJob::finished, this, [this](bool ok, const QString& error) {
        if (!ok) install_error_ = error;
        emit changed();
        load();
    });
    // Nothing reports Studio's window, so Launch only waits long enough to refuse a second start.
    launch_->set_settle(std::chrono::seconds(5));
    connect(launch_, &LaunchController::changed, this, &StudioController::changed);
}

bool StudioController::starting() const { return launch_->starting(); }

QString StudioController::launchError() const { return launch_->error(); }

void StudioController::load() {
    // A change during a read reads again once it lands, so the last word is the newest.
    if (loading_) {
        reload_ = true;
        return;
    }
    loading_ = true;
    // current.json in Studio's store has the Player's layout.
    worker_->Run(
        this, [store = store_](std::stop_token) { return settings::ReadRobloxUpdates(store); },
        [this](Result<settings::RobloxUpdates> read) {
            loading_ = false;
            known_ = true;
            installed_ = read && read->installed ? ToQString(read->installed->version_name) : QString();
            emit changed();
            if (reload_) {
                reload_ = false;
                load();
            }
        },
        OnQuit::kCancel);
}

void StudioController::install() {
    if (!canInstall()) return;
    install_error_.clear();
    QString error;
    if (!job_->Start(*updater_, {QStringLiteral("update"), QStringLiteral("--product"), QStringLiteral("studio")},
                     tr("Checking Roblox Studio…"), &error)) {
        install_error_ = error;
    }
    emit changed();
}

void StudioController::launch() {
    if (installed_.isEmpty() || job_->running()) return;
    launch_->Join({"--studio"});
}

void StudioController::dismissErrors() {
    install_error_.clear();
    launch_->dismissError();
    emit changed();
}

}
