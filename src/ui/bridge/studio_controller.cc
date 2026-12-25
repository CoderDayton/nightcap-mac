// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/studio_controller.h"

#include <QTimer>

#include <chrono>
#include <utility>

#include "bridge/launch_controller.h"
#include "bridge/value_convert.h"
#include "nightcap/instance/instance_lock.h"
#include "nightcap/settings/roblox_updates.h"

namespace nightcap::ui {

StudioController::StudioController(std::filesystem::path store, std::filesystem::path lock,
                                   std::optional<std::filesystem::path> updater, std::filesystem::path game_program,
                                   Worker* worker, QObject* parent)
    : QObject(parent),
      store_(std::move(store)),
      lock_(std::move(lock)),
      updater_(std::move(updater)),
      worker_(worker),
      job_(new UpdaterJob(this)),
      launch_(new LaunchController(std::move(game_program), this)),
      watch_(new QTimer(this)) {
    connect(job_, &UpdaterJob::changed, this, &StudioController::changed);
    connect(job_, &UpdaterJob::finished, this, [this](bool ok, const QString& error) {
        if (!ok) install_error_ = error;
        emit changed();
        load();
    });
    // Nothing reports Studio's window, and its lock comes well before it, so "starting" lasts a fixed time.
    launch_->set_settle(std::chrono::seconds(5));
    connect(launch_, &LaunchController::changed, this, &StudioController::changed);
    watch_->setInterval(std::chrono::seconds(2));
    connect(watch_, &QTimer::timeout, this, &StudioController::probe);
    connect(launch_, &LaunchController::launched, watch_, qOverload<>(&QTimer::start));
}

bool StudioController::starting() const { return launch_->starting(); }

QString StudioController::launchError() const { return launch_->error(); }

void StudioController::probe() {
    const Result<bool> held = instance::lock_held(lock_);
    const bool running = held && *held;
    if (!running && !starting()) {
        watch_->stop();
    } else if (!watch_->isActive()) {
        watch_->start();
    }
    if (running == running_) return;
    running_ = running;
    emit changed();
}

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
    probe();
    if (installed_.isEmpty() || job_->running() || running_) return;
    launch_->Join({"--studio"});
}

void StudioController::dismissErrors() {
    install_error_.clear();
    launch_->dismissError();
    emit changed();
}

}
