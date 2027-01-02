// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <chrono>

#include "bridge/worker.h"
#include "nightcap/settings/services.h"

namespace nightcap::ui {

class RestartController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(bool visible READ visible NOTIFY changed)
    Q_PROPERTY(QString text READ text NOTIFY changed)
    Q_PROPERTY(bool canRestart READ canRestart NOTIFY changed)
    Q_PROPERTY(bool restarting READ restarting NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(int pending READ pending NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool stopping READ stopping NOTIFY changed)

public:
    RestartController(settings::RunningNightcap running, Worker* worker, QObject* parent = nullptr);

    bool visible() const {
        const bool waiting = pending_ > 0 && state_.state != settings::RunningState::kNotRunning;
        return waiting || restarting_ || !error_.isEmpty();
    }
    QString text() const;
    bool canRestart() const { return state_.state == settings::RunningState::kRunning && !restarting_; }
    bool restarting() const { return restarting_; }
    bool stopping() const { return stopping_; }
    QString error() const { return error_; }
    int pending() const { return pending_; }
    bool running() const { return state_.state != settings::RunningState::kNotRunning || restarting_; }
    settings::RunningState state() const { return state_.state; }
    void set_timeout(std::chrono::milliseconds timeout) { timeout_ = timeout; }

    void NoteChange(bool needs_restart);

    Q_INVOKABLE void probe();
    Q_INVOKABLE void restart();
    // Asks the running game to quit, as closing its window would.
    Q_INVOKABLE void stop();
    // Has the running game show where its server is.
    void showLocation();
    Q_INVOKABLE void dismissError();

signals:
    void changed();
    void aboutToRestart();
    void restarted();

private:
    settings::RunningNightcap running_;
    Worker* worker_;
    settings::RunningProbe state_;
    std::chrono::milliseconds timeout_{std::chrono::minutes(2)};
    int pending_ = 0;
    int pending_at_restart_ = 0;
    bool probing_ = false;
    bool probe_again_ = false;
    bool restarting_ = false;
    bool stopping_ = false;
    QString error_;
};

}
