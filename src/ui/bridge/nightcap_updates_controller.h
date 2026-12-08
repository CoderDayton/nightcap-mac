// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <optional>

#include "bridge/updater_job.h"
#include "bridge/worker.h"
#include "nightcap/settings/nightcap_updates.h"

namespace nightcap::ui {

// Nightcap's own updates: the newest release on GitHub, and Update, which installs it the way this copy was installed.
class NightcapUpdatesController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(QString version READ version NOTIFY changed)
    Q_PROPERTY(QString kind READ kind NOTIFY changed)
    Q_PROPERTY(QString installKind READ installKind NOTIFY changed)
    Q_PROPERTY(QString latest READ latest NOTIFY changed)
    Q_PROPERTY(bool newer READ newer NOTIFY changed)
    Q_PROPERTY(bool canInstall READ canInstall NOTIFY changed)
    Q_PROPERTY(QString command READ command NOTIFY changed)
    Q_PROPERTY(QString note READ note NOTIFY changed)
    Q_PROPERTY(QString page READ page NOTIFY changed)
    Q_PROPERTY(bool canCheck READ canCheck NOTIFY changed)
    Q_PROPERTY(bool checking READ checking NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool installFailed READ installFailed NOTIFY changed)
    Q_PROPERTY(bool installing READ installing NOTIFY changed)
    Q_PROPERTY(int percent READ percent NOTIFY changed)
    Q_PROPERTY(QString progress READ progress NOTIFY changed)
    Q_PROPERTY(bool restartNeeded READ restartNeeded NOTIFY changed)

public:
    NightcapUpdatesController(QString version, std::optional<std::filesystem::path> updater, Worker* worker,
                              QObject* parent = nullptr);

    QString version() const { return version_; }
    // appimage, arch, deb, rpm, flatpak, nix or source; empty until the first check answers.
    QString kind() const { return state_ ? QString::fromStdString(state_->kind) : QString(); }
    // "AppImage", "Arch package", … for people.
    QString installKind() const;
    QString latest() const;
    bool newer() const { return state_ && state_->newer; }
    bool canInstall() const { return state_ && state_->can_install && !job_->running() && !restart_needed_; }
    QString command() const;
    QString note() const;
    QString page() const;
    bool canCheck() const { return updater_.has_value() && !checking_ && !job_->running(); }
    bool checking() const { return checking_; }
    QString message() const { return message_; }
    QString error() const { return error_; }
    // error() is from an install, not from a check.
    bool installFailed() const { return install_failed_; }
    bool installing() const { return job_->running(); }
    int percent() const { return job_->percent(); }
    QString progress() const { return job_->progress(); }
    bool restartNeeded() const { return restart_needed_; }

    // load() and Refresh() ask quietly, load() only until there's an answer; check() reports what it finds.
    Q_INVOKABLE void load();
    void Refresh();
    Q_INVOKABLE void check();
    Q_INVOKABLE void install();
    Q_INVOKABLE void dismiss();
    // For ui_shots, whose offline backend has none: a stand-in updater to answer check().
    void set_updater(std::filesystem::path updater) { updater_ = std::move(updater); }

signals:
    void changed();
    void answered();
    void installed(bool ok);

private:
    void Ask(bool force);
    void OnFinished(bool ok, const QString& error);

    QString version_;
    std::optional<std::filesystem::path> updater_;
    Worker* worker_;
    UpdaterJob* job_;
    std::optional<settings::NightcapUpdate> state_;
    bool checking_ = false;
    bool restart_needed_ = false;
    bool install_failed_ = false;
    QString message_;
    QString error_;
};

}
