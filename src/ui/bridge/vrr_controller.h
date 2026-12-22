// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

#include <functional>

#include "bridge/config_controller.h"
#include "bridge/worker.h"

namespace nightcap::ui {

enum class VrrSetting { kUnknown, kOn, kOff };

// Each reads what the desktop's tool prints: kscreen-doctor -j, busctl's Mutter GetCurrentState, swaymsg.
VrrSetting KdeVrrSetting(const QByteArray& json, const QString& screen);
VrrSetting GnomeVrrSetting(const QByteArray& json, const QString& screen);
VrrSetting SwayVrrSetting(const QByteArray& json, const QString& screen);

struct VrrStatus {
    // Why VRR cannot be picked; empty when it can.
    QString blocked;
    // What to tell someone who picks it; empty when nothing needs saying.
    QString notice;
    // No connected screen can do it: the game ignores a saved VRR limit.
    bool unavailable = false;
};

// Asks this computer about the named screen. Blocks on the desktop's tool.
using VrrSource = std::function<VrrStatus(const QString& screen)>;
VrrSource MakeVrrSource(QString desktops, bool sway);

class VrrController : public QObject {
    Q_OBJECT

public:
    VrrController(ConfigController* config, Worker* worker, VrrSource source, QObject* parent = nullptr);

    void refresh();

private:
    ConfigController* config_;
    Worker* worker_;
    VrrSource source_;
    bool busy_ = false;
};

}
