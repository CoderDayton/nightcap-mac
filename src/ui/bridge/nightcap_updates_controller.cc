// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/nightcap_updates_controller.h"

#include "bridge/value_convert.h"

namespace nightcap::ui {

NightcapUpdatesController::NightcapUpdatesController(QString version, std::optional<std::filesystem::path> updater,
                                                     Worker* worker, QObject* parent)
    : QObject(parent),
      version_(std::move(version)),
      updater_(std::move(updater)),
      worker_(worker),
      job_(new UpdaterJob(this)) {
    connect(job_, &UpdaterJob::changed, this, &NightcapUpdatesController::changed);
    connect(job_, &UpdaterJob::finished, this, &NightcapUpdatesController::OnFinished);
}

QString NightcapUpdatesController::installKind() const {
    if (!state_) return {};
    const std::string& kind = state_->kind;
    if (kind == "appimage") return tr("AppImage");
    if (kind == "arch") return tr("Arch package");
    if (kind == "deb") return tr("Debian package");
    if (kind == "rpm") return tr("Fedora package");
    if (kind == "flatpak") return tr("Flatpak");
    if (kind == "nix") return tr("Nix");
    return tr("Built from source");
}

QString NightcapUpdatesController::latest() const {
    return state_ && state_->latest ? ToQString(*state_->latest) : QString();
}

QString NightcapUpdatesController::command() const { return state_ ? ToQString(state_->command) : QString(); }

QString NightcapUpdatesController::note() const { return state_ ? ToQString(state_->note) : QString(); }

QString NightcapUpdatesController::page() const { return state_ ? ToQString(state_->page) : QString(); }

void NightcapUpdatesController::load() {
    if (state_ || checking_) return;
    Ask(false);
}

void NightcapUpdatesController::Refresh() {
    if (checking_ || job_->running()) return;
    Ask(false);
}

void NightcapUpdatesController::check() {
    if (!canCheck()) return;
    Ask(true);
}

void NightcapUpdatesController::Ask(bool force) {
    if (!updater_) return;
    checking_ = true;
    // The restart message stays until Nightcap restarts.
    if (force) {
        if (!restart_needed_) message_.clear();
        error_.clear();
        install_failed_ = false;
    }
    emit changed();
    worker_->Run(
        this,
        [updater = *updater_, force](std::stop_token stop) {
            return settings::CheckNightcapUpdate(updater, force, stop);
        },
        [this, force](Result<settings::NightcapUpdate> answer) {
            checking_ = false;
            if (answer) {
                state_ = std::move(*answer);
                if (force && state_->latest && !restart_needed_) {
                    message_ = state_->newer ? tr("Nightcap %1 is out").arg(ToQString(*state_->latest))
                                             : tr("Nightcap %1 is the newest release").arg(ToQString(*state_->latest));
                }
            } else if (force) {
                error_ = tr("Cannot check for a new Nightcap: %1").arg(ToQString(answer.error().message));
            }
            emit changed();
            if (answer) emit answered();
        },
        OnQuit::kCancel);
}

void NightcapUpdatesController::install() {
    if (!canInstall() || !updater_) return;
    message_.clear();
    error_.clear();
    install_failed_ = false;
    QString failure;
    if (!job_->Start(*updater_, {QStringLiteral("update"), QStringLiteral("--product"), QStringLiteral("nightcap")},
                     tr("Checking Nightcap…"), &failure)) {
        error_ = failure;
        install_failed_ = true;
    }
    emit changed();
}

void NightcapUpdatesController::OnFinished(bool ok, const QString& error) {
    if (ok) {
        restart_needed_ = true;
        message_ = tr("Nightcap %1 is installed. Restart Nightcap to use it").arg(latest());
    } else {
        error_ = tr("Nightcap was not updated: %1").arg(error);
        install_failed_ = true;
    }
    emit changed();
    emit installed(ok);
}

void NightcapUpdatesController::dismiss() {
    message_.clear();
    error_.clear();
    install_failed_ = false;
    emit changed();
}

}
