// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/updates_controller.h"

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <QProcessEnvironment>

#include <cerrno>
#include <csignal>
#include <cstring>

#include "app/packet_channel.h"
#include "bridge/value_convert.h"
#include "nightcap/desktop/dialog_packets.h"

namespace nightcap::ui {
namespace {

QString NewerThan(const std::optional<settings::RobloxBuild>& installed, const settings::RobloxBuild& latest) {
  if (!installed || installed->client_version == latest.client_version) return {};
  return ToQString(latest.version_name);
}

}

UpdatesController::UpdatesController(std::filesystem::path data_root, std::optional<std::filesystem::path> updater,
                                     Worker* worker, QObject* parent)
    : QObject(parent), data_root_(std::move(data_root)), updater_(std::move(updater)), worker_(worker) {}

UpdatesController::~UpdatesController() {
  if (process_ != nullptr) {
    process_->disconnect(this);
    process_->terminate();
    process_->waitForFinished(3000);
  }
  // Its notifier goes before the descriptor it watches.
  delete channel_;
  if (channel_fd_ >= 0) ::close(channel_fd_);
}

QString UpdatesController::installed() const {
  if (!read_error_.isEmpty()) return tr("Unknown: %1").arg(read_error_);
  if (!state_) return tr("Reading…");
  if (!state_->installed) return tr("Not installed yet");
  return tr("Roblox %1").arg(ToQString(state_->installed->version_name));
}

QString UpdatesController::installedName() const {
  return state_ && state_->installed ? ToQString(state_->installed->version_name) : QString();
}

QString UpdatesController::Describe(const std::optional<settings::RobloxBuild>& installed,
                                    const settings::RobloxBuild& latest) {
  const QString name = ToQString(latest.version_name);
  if (installed && installed->client_version == latest.client_version) {
    return tr("Roblox %1 is the newest build").arg(name);
  }
  return tr("Roblox %1 is out. Nightcap installs it the next time it starts, if updates are on").arg(name);
}

void UpdatesController::load() {
  if (loading_) return;
  loading_ = true;
  worker_->Run(
      this, [root = data_root_](std::stop_token) { return settings::ReadRobloxUpdates(root); },
      [this](Result<settings::RobloxUpdates> read) {
        loading_ = false;
        if (read) {
          state_ = std::move(*read);
          read_error_.clear();
          newer_ = state_->latest_seen ? NewerThan(state_->installed, *state_->latest_seen) : QString();
        } else {
          read_error_ = ToQString(read.error().message);
        }
        emit changed();
      },
      OnQuit::kCancel);
}

void UpdatesController::check() {
  if (!canCheck()) return;
  checking_ = true;
  message_.clear();
  error_.clear();
  emit changed();
  worker_->Run(
      this, [updater = *updater_](std::stop_token stop) { return settings::CheckLatestRoblox(updater, stop); },
      [this](Result<settings::RobloxBuild> latest) {
        checking_ = false;
        if (latest) {
          const std::optional<settings::RobloxBuild> current = state_ ? state_->installed : std::nullopt;
          message_ = Describe(current, *latest);
          newer_ = NewerThan(current, *latest);
        } else {
          error_ = tr("Cannot check for a new Roblox: %1").arg(ToQString(latest.error().message));
        }
        emit changed();
      },
      OnQuit::kCancel);
}

void UpdatesController::dismiss() {
  message_.clear();
  error_.clear();
  emit changed();
}

void UpdatesController::download() {
  if (!canDownload()) return;
  int ends[2] = {-1, -1};
  if (::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends) != 0) {
    download_error_ = tr("Cannot start the download: %1").arg(ToQString(std::strerror(errno)));
    emit changed();
    return;
  }
  channel_fd_ = ends[0];
  const int child_end = ends[1];
  auto* process = new QProcess(this);
  QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
  environment.insert(QStringLiteral("NIGHTCAP_UPDATE_PROGRESS_FD"), QString::number(child_end));
  process->setProcessEnvironment(environment);
  process->setProgram(ToQString(updater_->string()));
  process->setArguments({QStringLiteral("update")});
  process->setProcessChannelMode(QProcess::SeparateChannels);
  process->setStandardOutputFile(QProcess::nullDevice());
  // The socket's child end loses CLOEXEC in the child only, so the updater inherits it.
  process->setChildProcessModifier([child_end] {
    const int flags = ::fcntl(child_end, F_GETFD);
    if (flags >= 0) (void)::fcntl(child_end, F_SETFD, flags & ~FD_CLOEXEC);
  });
  connect(process, &QProcess::readyReadStandardError, this,
          [this, process] { output_.feed(process->readAllStandardError().toStdString()); });
  connect(process, &QProcess::finished, this, &UpdatesController::OnFinished);
  channel_ = new PacketChannel(channel_fd_, this);
  connect(channel_, &PacketChannel::packet, this, &UpdatesController::OnPacket);
  output_ = {};
  percent_ = -1;
  progress_ = tr("Checking Roblox…");
  download_error_.clear();
  process_ = process;
  process->start();
  ::close(child_end);
  if (!process->waitForStarted(5000)) {
    process_ = nullptr;
    process->deleteLater();
    download_error_ = tr("The updater didn't start: %1").arg(process->errorString());
    delete channel_;
    channel_ = nullptr;
    ::close(channel_fd_);
    channel_fd_ = -1;
  }
  emit changed();
}

void UpdatesController::OnPacket(char kind, const QByteArray& payload) {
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

void UpdatesController::OnFinished(int code, QProcess::ExitStatus status) {
  if (process_ != nullptr) output_.feed(process_->readAllStandardError().toStdString());
  output_.finish();
  if (process_ != nullptr) process_->deleteLater();
  process_ = nullptr;
  delete channel_;
  channel_ = nullptr;
  if (channel_fd_ >= 0) ::close(channel_fd_);
  channel_fd_ = -1;
  // On a crash Qt reports the signal as the exit code.
  const int wait_status = status == QProcess::NormalExit ? (code & 0xff) << 8 : code > 0 ? code & 0x7f : SIGKILL;
  if (status == QProcess::NormalExit && code == 0) {
    newer_.clear();
    progress_.clear();
    emit downloaded();
  } else {
    download_error_ = ToQString(update::exit_details(wait_status, output_.failure()));
  }
  percent_ = -1;
  emit changed();
  load();
}

void UpdatesController::dismissDownloadError() {
  download_error_.clear();
  emit changed();
}

}
