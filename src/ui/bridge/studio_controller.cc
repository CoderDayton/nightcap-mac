// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/studio_controller.h"

#include <QTimer>

#include <chrono>
#include <utility>

#include "bridge/launch_controller.h"
#include "nightcap/instance/instance_lock.h"

namespace nightcap::ui {

StudioController::StudioController(std::filesystem::path store, std::filesystem::path lock,
                                   std::optional<std::filesystem::path> updater, std::filesystem::path game_program,
                                   Worker* worker, QObject* parent)
    : QObject(parent),
      lock_(std::move(lock)),
      updates_(new UpdatesController(std::move(store), std::move(updater), worker, this, settings::RobloxApp::kStudio)),
      launch_(new LaunchController(std::move(game_program), this)),
      watch_(new QTimer(this)) {
    connect(updates_, &UpdatesController::changed, this, &StudioController::changed);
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
    if (!running) emit closed();
}

bool StudioController::ready() {
    probe();
    return !installed().isEmpty() && !updates_->downloading();
}

void StudioController::launch() {
    if (ready() && !running_) launch_->Join({"--studio"});
}

void StudioController::openFile(const std::filesystem::path& place) {
    if (ready()) launch_->Join({"--studio", place.string()});
}

void StudioController::openPlace(std::int64_t place, std::int64_t universe) {
    if (ready() && !running_)
        launch_->Join({"--studio", "--place-id", std::to_string(place), "--universe-id", std::to_string(universe)});
}

void StudioController::dismissErrors() {
    updates_->dismissDownloadError();
    launch_->dismissError();
}

}
