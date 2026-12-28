// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <filesystem>
#include <optional>

#include "bridge/updates_controller.h"
#include "bridge/worker.h"

class QTimer;

namespace nightcap::ui {

class LaunchController;

// Roblox Studio in the launcher: the installed build, its updates and Launch (`nightcap --studio`). Apart from the game's launch, so starting Studio never counts as playing.
class StudioController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(bool known READ known NOTIFY changed)
    // The installed version name, such as "0.751.0.7511598"; empty when Studio isn't installed.
    Q_PROPERTY(QString installed READ installed NOTIFY changed)
    // Installs and updates it, as Backend's `updates` does the Player.
    Q_PROPERTY(nightcap::ui::UpdatesController* updates READ updates CONSTANT)
    Q_PROPERTY(bool starting READ starting NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(QString launchError READ launchError NOTIFY changed)

public:
    // `lock` is the file a running Studio holds.
    StudioController(std::filesystem::path store, std::filesystem::path lock,
                     std::optional<std::filesystem::path> updater, std::filesystem::path game_program, Worker* worker,
                     QObject* parent = nullptr);

    // An unreadable record counts as not installed, so Install can replace it.
    bool known() const { return updates_->known() || updates_->unreadable(); }
    QString installed() const { return updates_->unreadable() ? QString() : updates_->installedName(); }
    UpdatesController* updates() const { return updates_; }
    bool starting() const;
    bool running() const { return running_; }
    QString launchError() const;

    void probe();
    Q_INVOKABLE void launch();
    // A running Studio opens the file too.
    void openFile(const std::filesystem::path& place);
    // A running Studio takes only files, so this needs it closed.
    void openPlace(std::int64_t place, std::int64_t universe);
    Q_INVOKABLE void dismissErrors();

signals:
    void changed();
    void closed();

private:
    // Installed and not downloading, with `running` up to date.
    bool ready();

    std::filesystem::path lock_;
    UpdatesController* updates_;
    LaunchController* launch_;
    QTimer* watch_;
    bool running_ = false;
};

}
