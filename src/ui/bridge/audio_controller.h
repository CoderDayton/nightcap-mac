// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <memory>

#include "bridge/config_controller.h"
#include "bridge/worker.h"
#include "nightcap/settings/services.h"

namespace nightcap::ui {

class AudioController : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("Provided by the application")
  Q_PROPERTY(bool busy READ busy NOTIFY changed)
  Q_PROPERTY(bool listed READ listed NOTIFY changed)
  Q_PROPERTY(QString note READ note NOTIFY changed)

 public:
  AudioController(ConfigController* config, Worker* worker, std::shared_ptr<settings::AudioDeviceSource> source,
                  QObject* parent = nullptr);

  bool busy() const { return busy_; }
  bool listed() const { return listed_; }
  QString note() const { return note_; }

  Q_INVOKABLE void refresh();

 signals:
  void changed();

 private:
  struct Listing {
    Result<std::vector<std::string>> output;
    Result<std::vector<std::string>> input;
  };

  void Fill(const Listing& listing);

  ConfigController* config_;
  Worker* worker_;
  std::shared_ptr<settings::AudioDeviceSource> source_;
  bool busy_ = false;
  bool listed_ = false;
  QString note_;
};

}
