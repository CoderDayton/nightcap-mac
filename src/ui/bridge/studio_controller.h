// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <optional>
#include <utility>

#include "bridge/updater_job.h"
#include "bridge/worker.h"

class QTimer;

namespace nightcap::ui {

class LaunchController;

// Roblox Studio in the launcher: the installed build, Install (`nightcap-updater update --product studio`) and
// Launch (`nightcap --studio`). Apart from the game's launch, so starting Studio never counts as playing.
class StudioController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(bool known READ known NOTIFY changed)
    // The installed version name, such as "0.751.0.7511598"; empty when Studio isn't installed.
    Q_PROPERTY(QString installed READ installed NOTIFY changed)
    Q_PROPERTY(bool canInstall READ canInstall NOTIFY changed)
    Q_PROPERTY(bool installing READ installing NOTIFY changed)
    // -1 until the updater sends a share.
    Q_PROPERTY(int percent READ percent NOTIFY changed)
    Q_PROPERTY(QString progress READ progress NOTIFY changed)
    Q_PROPERTY(QString installError READ installError NOTIFY changed)
    Q_PROPERTY(bool starting READ starting NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(QString launchError READ launchError NOTIFY changed)

public:
    // `lock` is the file a running Studio holds.
    StudioController(std::filesystem::path store, std::filesystem::path lock,
                     std::optional<std::filesystem::path> updater, std::filesystem::path game_program, Worker* worker,
                     QObject* parent = nullptr);

    bool known() const { return known_; }
    QString installed() const { return installed_; }
    bool canInstall() const { return updater_.has_value() && !job_->running(); }
    bool installing() const { return job_->running(); }
    int percent() const { return job_->percent(); }
    QString progress() const { return job_->progress(); }
    QString installError() const { return install_error_; }
    bool starting() const;
    bool running() const { return running_; }
    QString launchError() const;
    void set_updater(std::filesystem::path updater) { updater_ = std::move(updater); }

    Q_INVOKABLE void load();
    void probe();
    Q_INVOKABLE void install();
    Q_INVOKABLE void launch();
    Q_INVOKABLE void dismissErrors();

signals:
    void changed();

private:
    std::filesystem::path store_;
    std::filesystem::path lock_;
    std::optional<std::filesystem::path> updater_;
    Worker* worker_;
    UpdaterJob* job_;
    LaunchController* launch_;
    QTimer* watch_;
    bool running_ = false;
    bool known_ = false;
    bool loading_ = false;
    bool reload_ = false;
    QString installed_;
    QString install_error_;
};

}
