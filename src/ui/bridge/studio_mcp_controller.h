// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <filesystem>

#include "nightcap/runtime/env.h"

class QProcess;

namespace nightcap::ui {

struct StudioMcpTool {
    QString name;
    QString program;
    // Its own `mcp add` arguments, up to the command.
    QStringList add;
};

struct StudioMcpSetup {
    // What an AI tool runs to reach Studio, by how Nightcap is installed.
    QStringList command;
    // The installed ones.
    QList<StudioMcpTool> tools;
    // Where they were looked for, handed on as their PATH.
    QString path;

    static StudioMcpSetup Find(const runtime::Environment& environment, const std::filesystem::path& game_program);
};

// Connects AI tools to Studio through each tool's own `mcp add`.
class StudioMcpController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(QStringList tools READ tools CONSTANT)
    Q_PROPERTY(QString json READ json CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QStringList added READ added NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    explicit StudioMcpController(StudioMcpSetup setup, QObject* parent = nullptr);

    QStringList tools() const;
    QString json() const;
    bool busy() const { return process_ != nullptr; }
    QStringList added() const { return added_; }
    QString error() const { return error_; }

    Q_INVOKABLE void add(const QString& name);
    Q_INVOKABLE void dismiss();

signals:
    void changed();

private:
    void Finish(const QString& tool, const QString& error);

    StudioMcpSetup setup_;
    QPointer<QProcess> process_;
    QStringList added_;
    QString error_;
};

}
