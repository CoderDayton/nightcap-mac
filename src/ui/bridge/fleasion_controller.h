// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include "bridge/config_controller.h"
#include "bridge/worker.h"
#include "nightcap/settings/services.h"

namespace nightcap::ui {

class FleasionController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(QString text READ text NOTIFY changed)
    Q_PROPERTY(QString tone READ tone NOTIFY changed)
    Q_PROPERTY(bool blocked READ blocked NOTIFY changed)

public:
    FleasionController(ConfigController* config, Worker* worker, settings::FleasionProbe probe,
                       QObject* parent = nullptr);

    QString text() const;
    QString tone() const;
    bool blocked() const;
    settings::FleasionStatus status() const { return report_.status; }

    Q_INVOKABLE void poll();
    Q_INVOKABLE bool adopt();

signals:
    void changed();

private:
    settings::FleasionSetup Setup() const;

    ConfigController* config_;
    Worker* worker_;
    settings::FleasionProbe probe_;
    settings::FleasionReport report_;
    bool probing_ = false;
};

}
