// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/updater_job.h"

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <QProcessEnvironment>

#include <cerrno>
#include <csignal>
#include <cstring>

#include "app/packet_channel.h"
#include "bridge/value_convert.h"
#include "nightcap/desktop/dialog_packets.h"

namespace nightcap::ui {

UpdaterJob::UpdaterJob(QObject* parent) : QObject(parent) {}

UpdaterJob::~UpdaterJob() {
    if (process_ != nullptr) {
        process_->disconnect(this);
        process_->terminate();
        process_->waitForFinished(3000);
    }
    CloseChannel();
}

void UpdaterJob::CloseChannel() {
    // Its notifier goes before the descriptor it watches.
    delete channel_;
    channel_ = nullptr;
    if (channel_fd_ >= 0) ::close(channel_fd_);
    channel_fd_ = -1;
}

bool UpdaterJob::Start(const std::filesystem::path& updater, const QStringList& arguments, const QString& first_step,
                       QString* error) {
    if (running()) return false;
    int ends[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends) != 0) {
        *error = tr("Cannot start the updater: %1").arg(ToQString(std::strerror(errno)));
        return false;
    }
    channel_fd_ = ends[0];
    const int child_end = ends[1];
    auto* process = new QProcess(this);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("NIGHTCAP_UPDATE_PROGRESS_FD"), QString::number(child_end));
    process->setProcessEnvironment(environment);
    process->setProgram(ToQString(updater.string()));
    process->setArguments(arguments);
    process->setProcessChannelMode(QProcess::SeparateChannels);
    process->setStandardOutputFile(QProcess::nullDevice());
    // The socket's child end loses CLOEXEC in the child only, so the updater inherits it.
    process->setChildProcessModifier([child_end] {
        const int flags = ::fcntl(child_end, F_GETFD);
        if (flags >= 0) (void)::fcntl(child_end, F_SETFD, flags & ~FD_CLOEXEC);
    });
    connect(process, &QProcess::readyReadStandardError, this,
            [this, process] { output_.feed(process->readAllStandardError().toStdString()); });
    connect(process, &QProcess::finished, this, &UpdaterJob::OnFinished);
    channel_ = new PacketChannel(channel_fd_, this);
    connect(channel_, &PacketChannel::packet, this, &UpdaterJob::OnPacket);
    output_ = {};
    percent_ = -1;
    progress_ = first_step;
    process_ = process;
    process->start();
    ::close(child_end);
    if (!process->waitForStarted(5000)) {
        process_ = nullptr;
        process->deleteLater();
        *error = tr("The updater didn't start: %1").arg(process->errorString());
        CloseChannel();
        progress_.clear();
        return false;
    }
    emit changed();
    return true;
}

void UpdaterJob::OnPacket(char kind, const QByteArray& payload) {
    if (kind == desktop::kPacketPercent) {
        bool ok = false;
        const int value = payload.toInt(&ok);
        if (ok && value >= 0 && value <= 100) percent_ = value;
    } else if (kind == desktop::kPacketProgress) {
        progress_ = QString::fromUtf8(payload).replace(QStringLiteral("..."), QStringLiteral("…"));
    } else {
        return;
    }
    emit changed();
}

void UpdaterJob::OnFinished(int code, QProcess::ExitStatus status) {
    if (process_ != nullptr) output_.feed(process_->readAllStandardError().toStdString());
    output_.finish();
    if (process_ != nullptr) process_->deleteLater();
    process_ = nullptr;
    CloseChannel();
    // On a crash Qt reports the signal as the exit code.
    const int wait_status = status == QProcess::NormalExit ? (code & 0xff) << 8 : code > 0 ? code & 0x7f : SIGKILL;
    const bool ok = status == QProcess::NormalExit && code == 0;
    percent_ = -1;
    progress_.clear();
    emit finished(ok, ok ? QString() : ToQString(update::exit_details(wait_status, output_.failure())));
}

}
