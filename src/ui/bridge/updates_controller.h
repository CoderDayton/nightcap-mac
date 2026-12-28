// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <optional>
#include <set>

#include "bridge/updater_job.h"
#include "bridge/worker.h"
#include "nightcap/settings/roblox_updates.h"

namespace nightcap::ui {

// One installed Roblox app (the Player or Studio), whether a newer build is out or the Player can still join games,
// and the launcher's Download: `nightcap-updater update`.
class UpdatesController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(QString installed READ installed NOTIFY changed)
    Q_PROPERTY(QString installedName READ installedName NOTIFY changed)
    Q_PROPERTY(bool known READ known NOTIFY changed)
    Q_PROPERTY(bool notInstalled READ notInstalled NOTIFY changed)
    Q_PROPERTY(QString newer READ newer NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(bool required READ required NOTIFY changed)
    Q_PROPERTY(bool canCheck READ canCheck NOTIFY changed)
    Q_PROPERTY(bool checking READ checking NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool canDownload READ canDownload NOTIFY changed)
    Q_PROPERTY(bool downloading READ downloading NOTIFY changed)
    Q_PROPERTY(int percent READ percent NOTIFY changed)
    Q_PROPERTY(QString progress READ progress NOTIFY changed)
    Q_PROPERTY(QString downloadError READ downloadError NOTIFY changed)
    // A build that came out while the app was open, left for Download because the installed one still works.
    Q_PROPERTY(bool waits READ waits NOTIFY changed)
    // How big Download Roblox is, such as "160 MB"; empty when unknown.
    Q_PROPERTY(QString downloadSize READ downloadSize NOTIFY changed)

public:
    UpdatesController(std::filesystem::path data_root, std::optional<std::filesystem::path> updater, Worker* worker,
                      QObject* parent = nullptr, settings::RobloxApp app = settings::RobloxApp::kPlayer);
    ~UpdatesController() override = default;

    QString installed() const;
    QString installedName() const;
    bool known() const { return state_.has_value(); }
    bool unreadable() const { return !read_error_.isEmpty(); }
    bool notInstalled() const { return state_.has_value() && !state_->installed.has_value(); }
    // The version name of a build newer than the installed one, once a check found it.
    QString newer() const { return newer_; }
    // Missing, or too old to join games.
    bool required() const {
        return assessment_ && (assessment_->state == "required" || assessment_->state == "missing");
    }
    // Installed, and a newer build is out.
    bool behind() const {
        return assessment_ && (assessment_->state == "available" || assessment_->state == "required");
    }
    QString newest() const { return assessment_ ? QString::fromStdString(assessment_->newest) : QString(); }
    // "missing", "current", "available" or "required"; empty until a check answers.
    QString state() const { return assessment_ ? QString::fromStdString(assessment_->state) : QString(); }
    bool canCheck() const { return updater_.has_value() && !checking_ && !job_->running(); }
    bool checking() const { return checking_; }
    QString message() const { return message_; }
    QString error() const { return error_; }
    bool canDownload() const { return updater_.has_value() && !job_->running(); }
    bool downloading() const { return job_->running(); }
    // -1 until the updater sends a share.
    int percent() const { return job_->percent(); }
    QString progress() const { return job_->progress(); }
    QString downloadError() const { return download_error_; }
    QString downloadSize() const;
    bool waits() const { return known_at_close_ && *known_at_close_ != newest() && !required(); }

    Q_INVOKABLE void load();
    Q_INVOKABLE void check();
    Q_INVOKABLE void dismiss();
    Q_INVOKABLE void download();
    Q_INVOKABLE void dismissDownloadError();
    // Asks quietly: online when the launcher opens, offline after the installed files change.
    void Assess(bool online);
    // Installs without a click.
    void DownloadAutomatically();
    // The same for a newer build that doesn't wait, once per build so a failed one isn't retried in a loop.
    bool TryAutomatic();
    // The app closed. A build found after its first close waits for Download, so it can't hold up the next start.
    void NoteClosed();
    void set_updater(std::filesystem::path updater) { updater_ = std::move(updater); }

signals:
    void changed();
    void assessed();
    void downloaded();
    void downloadFailed();

private:
    QString Name() const;
    void Ask(bool online, bool report);
    void StartDownload(bool automatic);
    void OnFinished(bool ok, const QString& error);

    std::filesystem::path data_root_;
    std::optional<std::filesystem::path> updater_;
    Worker* worker_;
    settings::RobloxApp app_;
    std::optional<settings::RobloxUpdates> state_;
    std::optional<settings::RobloxAssessment> assessment_;
    QString read_error_;
    std::set<QString> tried_;
    std::optional<QString> known_at_close_;
    bool loading_ = false;
    bool reload_ = false;
    bool checking_ = false;
    std::optional<bool> again_;
    QString message_;
    QString error_;
    QString newer_;
    UpdaterJob* job_;
    QString download_error_;
};

}
