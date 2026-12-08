// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include "bridge/worker.h"
#include "nightcap/settings/services.h"

namespace nightcap::ui {

class StorageController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(QString usage READ usage NOTIFY changed)
    Q_PROPERTY(bool canClear READ canClear NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    StorageController(settings::CachePaths paths, std::optional<instance::InstanceDir> running, Worker* worker,
                      QObject* parent = nullptr);

    QString usage() const;
    bool canClear() const { return measured_ && bytes_ > 0 && !busy_; }
    bool busy() const { return busy_; }
    QString message() const { return message_; }
    QString error() const { return error_; }

    Q_INVOKABLE void measure();
    Q_INVOKABLE void clear();
    Q_INVOKABLE void dismiss();

signals:
    void changed();

private:
    settings::CachePaths paths_;
    std::optional<instance::InstanceDir> running_;
    Worker* worker_;
    std::uintmax_t bytes_ = 0;
    bool measured_ = false;
    bool measuring_ = false;
    bool busy_ = false;
    QString message_;
    QString error_;
};

}
