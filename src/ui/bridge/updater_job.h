// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QStringList>

#include <filesystem>

#include "nightcap/update/client.h"

namespace nightcap::ui {

class PacketChannel;

// One `nightcap-updater` run with its progress packets on a socket, the same ones the startup progress window reads.
class UpdaterJob : public QObject {
    Q_OBJECT

public:
    explicit UpdaterJob(QObject* parent = nullptr);
    ~UpdaterJob() override;

    // False, with `error` set, when the updater did not start.
    bool Start(const std::filesystem::path& updater, const QStringList& arguments, const QString& first_step,
               QString* error);
    bool running() const { return process_ != nullptr; }
    // -1 until the updater sends a share.
    int percent() const { return percent_; }
    QString progress() const { return progress_; }

signals:
    void changed();
    // `error` is the updater's own reason when it failed.
    void finished(bool ok, const QString& error);

private:
    void OnPacket(char kind, const QByteArray& payload);
    void OnFinished(int code, QProcess::ExitStatus status);
    void CloseChannel();

    QPointer<QProcess> process_;
    PacketChannel* channel_ = nullptr;
    int channel_fd_ = -1;
    update::UpdaterOutput output_;
    int percent_ = -1;
    QString progress_;
};

}
