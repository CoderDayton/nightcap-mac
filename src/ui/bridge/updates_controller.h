// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <optional>

#include "bridge/worker.h"
#include "nightcap/settings/roblox_updates.h"
#include "nightcap/update/client.h"

namespace nightcap::ui {

class PacketChannel;

// The installed Roblox, newer builds, and the launcher's Download: `nightcap-updater update` with its progress
// packets on a socket, the same ones the startup progress window reads.
class UpdatesController : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("Provided by the application")
  Q_PROPERTY(QString installed READ installed NOTIFY changed)
  Q_PROPERTY(QString installedName READ installedName NOTIFY changed)
  Q_PROPERTY(bool known READ known NOTIFY changed)
  Q_PROPERTY(bool notInstalled READ notInstalled NOTIFY changed)
  Q_PROPERTY(QString newer READ newer NOTIFY changed)
  Q_PROPERTY(bool canCheck READ canCheck NOTIFY changed)
  Q_PROPERTY(bool checking READ checking NOTIFY changed)
  Q_PROPERTY(QString message READ message NOTIFY changed)
  Q_PROPERTY(QString error READ error NOTIFY changed)
  Q_PROPERTY(bool canDownload READ canDownload NOTIFY changed)
  Q_PROPERTY(bool downloading READ downloading NOTIFY changed)
  Q_PROPERTY(int percent READ percent NOTIFY changed)
  Q_PROPERTY(QString progress READ progress NOTIFY changed)
  Q_PROPERTY(QString downloadError READ downloadError NOTIFY changed)

 public:
  UpdatesController(std::filesystem::path data_root, std::optional<std::filesystem::path> updater, Worker* worker,
                    QObject* parent = nullptr);
  ~UpdatesController() override;

  QString installed() const;
  QString installedName() const;
  bool known() const { return state_.has_value(); }
  bool notInstalled() const { return state_.has_value() && !state_->installed.has_value(); }
  // The version name of a build newer than the installed one, once a check found it.
  QString newer() const { return newer_; }
  bool canCheck() const { return updater_.has_value() && !checking_ && process_ == nullptr; }
  bool checking() const { return checking_; }
  QString message() const { return message_; }
  QString error() const { return error_; }
  bool canDownload() const { return updater_.has_value() && process_ == nullptr; }
  bool downloading() const { return process_ != nullptr; }
  // -1 until the updater sends a share.
  int percent() const { return percent_; }
  QString progress() const { return progress_; }
  QString downloadError() const { return download_error_; }

  static QString Describe(const std::optional<settings::RobloxBuild>& installed, const settings::RobloxBuild& latest);

  Q_INVOKABLE void load();
  Q_INVOKABLE void check();
  Q_INVOKABLE void dismiss();
  Q_INVOKABLE void download();
  Q_INVOKABLE void dismissDownloadError();

 signals:
  void changed();
  void downloaded();

 private:
  void OnPacket(char kind, const QByteArray& payload);
  void OnFinished(int code, QProcess::ExitStatus status);

  std::filesystem::path data_root_;
  std::optional<std::filesystem::path> updater_;
  Worker* worker_;
  std::optional<settings::RobloxUpdates> state_;
  QString read_error_;
  bool loading_ = false;
  bool checking_ = false;
  QString message_;
  QString error_;
  QString newer_;
  QPointer<QProcess> process_;
  PacketChannel* channel_ = nullptr;
  int channel_fd_ = -1;
  update::UpdaterOutput output_;
  int percent_ = -1;
  QString progress_;
  QString download_error_;
};

}
