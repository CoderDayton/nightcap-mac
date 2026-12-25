// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/updates_controller.h"

#include <QLocale>

#include <string>
#include <utility>

#include "bridge/value_convert.h"

namespace nightcap::ui {

UpdatesController::UpdatesController(std::filesystem::path data_root, std::optional<std::filesystem::path> updater,
                                     Worker* worker, QObject* parent, settings::RobloxApp app)
    : QObject(parent),
      data_root_(std::move(data_root)),
      updater_(std::move(updater)),
      worker_(worker),
      app_(app),
      job_(new UpdaterJob(this)) {
    connect(job_, &UpdaterJob::changed, this, &UpdatesController::changed);
    connect(job_, &UpdaterJob::finished, this, &UpdatesController::OnFinished);
}

QString UpdatesController::Name() const {
    return app_ == settings::RobloxApp::kStudio ? QStringLiteral("Roblox Studio") : QStringLiteral("Roblox");
}

QString UpdatesController::installed() const {
    if (!read_error_.isEmpty()) return tr("Unknown: %1").arg(read_error_);
    if (!state_) return tr("Reading…");
    if (!state_->installed) return tr("Not installed yet");
    return tr("%1 %2").arg(Name(), ToQString(state_->installed->version_name));
}

QString UpdatesController::installedName() const {
    return state_ && state_->installed ? ToQString(state_->installed->version_name) : QString();
}

QString UpdatesController::downloadSize() const {
    if (!assessment_ || !assessment_->download_bytes) return {};
    return QLocale().formattedDataSize(static_cast<qint64>(*assessment_->download_bytes), 0, QLocale::DataSizeSIFormat);
}

void UpdatesController::load() {
    // A change during a read reads again once it lands, so the last word is the newest.
    if (loading_) {
        reload_ = true;
        return;
    }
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
            if (std::exchange(reload_, false)) load();
        },
        OnQuit::kCancel);
}

void UpdatesController::check() {
    if (!canCheck()) return;
    Ask(true, true);
}

void UpdatesController::Assess(bool online) {
    if (!updater_) return;
    if (checking_) {
        again_ = again_.value_or(false) || online;
        return;
    }
    Ask(online, false);
}

void UpdatesController::Ask(bool online, bool report) {
    checking_ = true;
    if (report) {
        message_.clear();
        error_.clear();
    }
    emit changed();
    worker_->Run(
        this,
        [updater = *updater_, online, app = app_](std::stop_token stop) {
            return settings::AssessInstalledRoblox(updater, online, stop, app);
        },
        [this, report](Result<settings::RobloxAssessment> answer) {
            checking_ = false;
            if (answer) {
                // An offline check never sizes the download; the build it names is still the one sized before.
                if (assessment_ && !answer->download_bytes && answer->state == "missing" &&
                    answer->newest == assessment_->newest) {
                    answer->download_bytes = assessment_->download_bytes;
                }
                assessment_ = std::move(*answer);
                newer_ = behind() ? ToQString(assessment_->newest) : QString();
                if (report && assessment_->stale) {
                    error_ = tr("Cannot check for a new %1: Roblox didn't answer").arg(Name());
                } else if (report && !assessment_->newest.empty()) {
                    message_ = behind() ? tr("%1 %2 is out").arg(Name(), newer_)
                                        : tr("%1 %2 is the newest build").arg(Name(), ToQString(assessment_->newest));
                }
            } else if (report) {
                error_ = tr("Cannot check for a new %1: %2").arg(Name(), ToQString(answer.error().message));
            }
            emit changed();
            if (answer) emit assessed();
            if (const std::optional<bool> again = std::exchange(again_, std::nullopt)) Assess(*again);
        },
        OnQuit::kCancel);
}

void UpdatesController::dismiss() {
    message_.clear();
    error_.clear();
    emit changed();
}

void UpdatesController::download() { StartDownload(false); }

void UpdatesController::DownloadAutomatically() { StartDownload(true); }

bool UpdatesController::TryAutomatic() {
    if (!behind() || waits() || !tried_.insert(newest()).second) return false;
    DownloadAutomatically();
    return true;
}

void UpdatesController::NoteClosed() {
    if (known_at_close_) return;
    known_at_close_ = newest();
    emit changed();
}

void UpdatesController::StartDownload(bool automatic) {
    if (!canDownload()) return;
    download_error_.clear();
    QString error;
    QStringList arguments{QStringLiteral("update")};
    if (app_ == settings::RobloxApp::kStudio) arguments << QStringLiteral("--product") << QStringLiteral("studio");
    if (automatic) arguments << QStringLiteral("--automatic");
    if (!job_->Start(*updater_, arguments, tr("Checking %1…").arg(Name()), &error)) download_error_ = error;
    emit changed();
    if (!download_error_.isEmpty()) emit downloadFailed();
}

void UpdatesController::OnFinished(bool ok, const QString& error) {
    if (!ok) download_error_ = error;
    emit changed();
    load();
    Assess(false);
    if (ok) {
        emit downloaded();
    } else {
        emit downloadFailed();
    }
}

void UpdatesController::dismissDownloadError() {
    download_error_.clear();
    emit changed();
}

}
