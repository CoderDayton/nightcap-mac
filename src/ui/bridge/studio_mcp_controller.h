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
    // Its own `mcp add` and `mcp remove` arguments.
    QStringList add;
    QStringList remove;
    // Where it keeps the servers for all projects: Claude Code's JSON or Codex's TOML.
    std::filesystem::path settings;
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

// Connects AI tools to Studio and disconnects them; what's connected is read from each tool's settings.
class StudioMcpController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(QStringList tools READ tools CONSTANT)
    Q_PROPERTY(QString json READ json CONSTANT)
    Q_PROPERTY(QString busy READ busy NOTIFY changed)
    Q_PROPERTY(QStringList added READ added NOTIFY changed)
    Q_PROPERTY(QStringList touched READ touched NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    explicit StudioMcpController(StudioMcpSetup setup, QObject* parent = nullptr);

    QStringList tools() const;
    QString json() const;
    QString busy() const { return busy_; }
    QStringList added() const { return added_; }
    // Tools whose entry changed while the window was open; a running one has to restart to notice.
    QStringList touched() const { return touched_; }
    QString error() const { return error_; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void add(const QString& name);
    Q_INVOKABLE void remove(const QString& name);
    Q_INVOKABLE void dismiss();

signals:
    void changed();

private:
    const StudioMcpTool* Ready(const QString& name);
    void Run(const StudioMcpTool& tool, const QStringList& arguments);
    void Finish(const QString& name, const QString& error);

    StudioMcpSetup setup_;
    QPointer<QProcess> process_;
    QString busy_;
    QStringList added_;
    QStringList touched_;
    QString error_;
};

}
