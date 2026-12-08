// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <filesystem>

#include "bridge/desktop.h"
#include "bridge/worker.h"

namespace nightcap::ui {

class AppInfo : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)
    Q_PROPERTY(QString logFolder READ logFolder CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString note READ note NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    static constexpr int kLogLines = 200;

    AppInfo(std::filesystem::path logs_root, Desktop* desktop, Worker* worker, QObject* parent = nullptr);

    QString version() const;
    QString qtVersion() const;
    QString logFolder() const;
    bool busy() const { return busy_; }
    QString note() const { return note_; }
    QString error() const { return error_; }

    static QString LastLines(const QString& text, int lines);

    Q_INVOKABLE void copyVersion();
    Q_INVOKABLE void copyRecentLog();
    Q_INVOKABLE void openLogFolder();
    Q_INVOKABLE void dismiss();

signals:
    void changed();

private:
    std::filesystem::path logs_root_;
    Desktop* desktop_;
    Worker* worker_;
    bool busy_ = false;
    QString note_;
    QString error_;
};

}
