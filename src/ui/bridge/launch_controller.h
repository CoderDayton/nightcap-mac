// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace nightcap::ui {

// Starts the game from Settings: Play follows vr.mode, Play in VR adds --vr.
class LaunchController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool starting READ starting NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool vrReady READ vrReady NOTIFY changed)
    Q_PROPERTY(QString vrMissing READ vrMissing NOTIFY changed)

public:
    explicit LaunchController(std::filesystem::path program, QObject* parent = nullptr);

    bool available() const { return !program_.empty(); }
    bool starting() const { return starting_; }
    QString error() const { return error_; }
    bool vrReady() const { return vr_missing_.isEmpty(); }
    // Why Play in VR can't start, from the runtime check; empty when it can.
    QString vrMissing() const { return vr_missing_; }
    void SetVrMissing(const QString& reason);
    // The longest the buttons wait for the game to show up as running.
    void set_settle(std::chrono::milliseconds settle) { settle_ = settle; }
    // The game is up (or gone): the buttons follow the running state again.
    void Settle();
    // The running game was seen: emits shown() once for the launch that started it.
    void Shown();

    Q_INVOKABLE void play(bool vr);
    // A roblox: link; a running Nightcap takes it over.
    Q_INVOKABLE void open(const QString& link);
    Q_INVOKABLE void dismissError();
    // `nightcap` with these arguments: a start that waited for a Roblox update.
    void Join(std::vector<std::string> arguments);

signals:
    void changed();
    void launched();
    void shown();

private:
    void Start(std::vector<std::string> arguments);

    std::filesystem::path program_;
    std::chrono::milliseconds settle_{std::chrono::seconds(60)};
    bool starting_ = false;
    // Tells a late timer from an earlier launch apart from the current one.
    int launch_count_ = 0;
    QString error_;
    QString vr_missing_;
};

}
