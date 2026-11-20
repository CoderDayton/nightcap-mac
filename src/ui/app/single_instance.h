// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QSocketNotifier>
#include <QString>

#include <filesystem>
#include <string_view>

#include "nightcap/runtime/environment.h"

namespace nightcap::ui {

class SingleInstance : public QObject {
  Q_OBJECT

 public:
  enum class Role { kFirst, kSecond, kUnavailable };

  static std::filesystem::path SocketFor(const runtime::Environment& environment,
                                         const std::filesystem::path& config_root);

  explicit SingleInstance(std::filesystem::path socket, QObject* parent = nullptr);
  ~SingleInstance() override;

  Role Claim(std::string_view activation_token = {});
  void Watch();

 signals:
  void raiseRequested(const QString& activation_token);

 private:
  void OnPeer();
  void Release();

  std::filesystem::path socket_;
  int lock_ = -1;
  int server_ = -1;
  QSocketNotifier* notifier_ = nullptr;
};

}
