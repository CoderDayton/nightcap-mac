// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <optional>

#include "bridge/worker.h"
#include "nightcap/settings/roblox_updates.h"

namespace nightcap::ui {

class UpdatesController : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("Provided by the application")
  Q_PROPERTY(QString installed READ installed NOTIFY changed)
  Q_PROPERTY(bool canCheck READ canCheck NOTIFY changed)
  Q_PROPERTY(bool checking READ checking NOTIFY changed)
  Q_PROPERTY(QString message READ message NOTIFY changed)
  Q_PROPERTY(QString error READ error NOTIFY changed)

 public:
  UpdatesController(std::filesystem::path data_root, std::optional<std::filesystem::path> updater, Worker* worker,
                    QObject* parent = nullptr);

  QString installed() const;
  bool canCheck() const { return updater_.has_value() && !checking_; }
  bool checking() const { return checking_; }
  QString message() const { return message_; }
  QString error() const { return error_; }

  static QString Describe(const std::optional<settings::RobloxBuild>& installed, const settings::RobloxBuild& latest);

  Q_INVOKABLE void load();
  Q_INVOKABLE void check();
  Q_INVOKABLE void dismiss();

 signals:
  void changed();

 private:
  std::filesystem::path data_root_;
  std::optional<std::filesystem::path> updater_;
  Worker* worker_;
  std::optional<settings::RobloxUpdates> state_;
  QString read_error_;
  bool loading_ = false;
  bool checking_ = false;
  QString message_;
  QString error_;
};

}
