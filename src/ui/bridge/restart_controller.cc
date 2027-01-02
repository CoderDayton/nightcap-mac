// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/restart_controller.h"

#include <cstdio>

#include "bridge/value_convert.h"

namespace nightcap::ui {

RestartController::RestartController(settings::RunningNightcap running, Worker* worker, QObject* parent)
    : QObject(parent), running_(std::move(running)), worker_(worker) {}

QString RestartController::text() const {
    if (restarting_) return tr("Restarting Nightcap…");
    switch (state_.state) {
    case settings::RunningState::kRunning:
        return pending_ == 1 ? tr("Nightcap is running · 1 change applies after a restart")
                             : tr("Nightcap is running · %1 changes apply after a restart").arg(pending_);
    case settings::RunningState::kUnreachable:
        return tr("Nightcap can't be reached (%1) · changes apply the next time it starts")
            .arg(ToQString(state_.reason));
    case settings::RunningState::kNotRunning: break;
    }
    return tr("Nightcap isn't running · changes apply next start");
}

void RestartController::NoteChange(bool needs_restart) {
    if (needs_restart) {
        ++pending_;
        emit changed();
    }
    probe();
}

void RestartController::probe() {
    if (probing_) {
        probe_again_ = true;
        return;
    }
    probing_ = true;
    worker_->Run(
        this, [running = running_](std::stop_token) { return running.Probe(); },
        [this](settings::RunningProbe result) {
            probing_ = false;
            state_ = std::move(result);
            emit changed();
            if (std::exchange(probe_again_, false)) probe();
        });
}

void RestartController::restart() {
    if (!canRestart()) return;
    emit aboutToRestart();
    restarting_ = true;
    error_.clear();
    pending_at_restart_ = pending_;
    emit changed();
    worker_->Run(
        this, [running = running_, timeout = timeout_](std::stop_token stop) { return running.Restart(timeout, stop); },
        [this](Result<void> result) {
            restarting_ = false;
            if (result) {
                pending_ -= pending_at_restart_;
                emit restarted();
            } else {
                error_ = ToQString(result.error().message);
            }
            emit changed();
            probe();
        });
}

void RestartController::stop() {
    if (stopping_ || restarting_ || state_.state != settings::RunningState::kRunning) return;
    stopping_ = true;
    error_.clear();
    emit changed();
    worker_->Run(
        this, [running = running_, timeout = timeout_](std::stop_token stop) { return running.Stop(timeout, stop); },
        [this](Result<void> result) {
            stopping_ = false;
            if (!result) error_ = ToQString(result.error().message);
            emit changed();
            probe();
        });
}

void RestartController::showLocation() {
    worker_->Run(
        this, [running = running_](std::stop_token) { return running.ShowLocation(); },
        [](Result<void> result) {
            if (result) return;
            std::fprintf(stderr, "[launcher] can't show the server location: %s\n", result.error().message.c_str());
        });
}

void RestartController::dismissError() {
    error_.clear();
    emit changed();
}

}
