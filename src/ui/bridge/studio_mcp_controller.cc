// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/studio_mcp_controller.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <string>
#include <utility>

#include "bridge/value_convert.h"
#include "nightcap/desktop/app_menu.h"
#include "nightcap/instance/spawn.h"

namespace nightcap::ui {
namespace {

constexpr int kAddTimeoutMs = 30'000;
const QString kServer = QStringLiteral("robloxstudio");
// Per-user install folders that a shell adds to PATH and a desktop session often doesn't.
constexpr const char* kUserFolders[] = {".local/bin", ".bun/bin", ".opencode/bin", ".npm-global/bin", ".claude/local"};

QString Quoted(const QString& text) {
    const QByteArray array = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(array.mid(1, array.size() - 2));
}

}

StudioMcpSetup StudioMcpSetup::Find(const runtime::Environment& environment,
                                    const std::filesystem::path& game_program) {
    const QStringList path = ToQString(environment.GetOr("PATH", "")).split(u':', Qt::SkipEmptyParts);
    QStringList user;
    if (const std::string home = environment.GetOr("HOME", ""); !home.empty()) {
        for (const char* folder : kUserFolders) user << QDir(ToQString(home)).filePath(QLatin1StringView(folder));
    }
    const auto find = [](const QString& name, const QStringList& folders) {
        return folders.isEmpty() ? QString() : QStandardPaths::findExecutable(name, folders);
    };
    StudioMcpSetup setup;
    setup.path = (path + user).join(u':');
    const QList<StudioMcpTool> known{
        {QStringLiteral("Claude Code"),
         QStringLiteral("claude"),
         {QStringLiteral("mcp"), QStringLiteral("add"), QStringLiteral("--scope"), QStringLiteral("user"), kServer,
          QStringLiteral("--")}},
        {QStringLiteral("Codex"),
         QStringLiteral("codex"),
         {QStringLiteral("mcp"), QStringLiteral("add"), kServer, QStringLiteral("--")}},
        {QStringLiteral("OpenCode"),
         QStringLiteral("opencode"),
         {QStringLiteral("mcp"), QStringLiteral("add"), kServer, QStringLiteral("--global"), QStringLiteral("--")}}};
    for (StudioMcpTool tool : known) {
        tool.program = find(tool.program, path + user);
        if (!tool.program.isEmpty()) setup.tools.append(tool);
    }
    const std::string flatpak = environment.GetOr("FLATPAK_ID", "");
    const std::filesystem::path appimage = desktop::running_appimage(environment);
    // The first two put their own nightcap on this PATH, which nothing outside can run.
    if (!flatpak.empty()) {
        setup.command = {QStringLiteral("flatpak"), QStringLiteral("run"), ToQString(flatpak)};
    } else if (!appimage.empty()) {
        setup.command = {ToQString(appimage.string())};
    } else if (!find(QStringLiteral("nightcap"), path + user.mid(0, 1)).isEmpty()) {
        setup.command = {QStringLiteral("nightcap")};
    } else {
        setup.command = {ToQString(game_program.string())};
    }
    setup.command.append(QStringLiteral("--studio-mcp"));
    return setup;
}

StudioMcpController::StudioMcpController(StudioMcpSetup setup, QObject* parent)
    : QObject(parent), setup_(std::move(setup)) {}

// Written by hand: QJsonDocument sorts keys, which puts the arguments above the command.
QString StudioMcpController::json() const {
    QStringList args;
    for (const QString& argument : setup_.command.mid(1)) args << Quoted(argument);
    return QStringLiteral(
               "{\n"
               "  \"mcpServers\": {\n"
               "    %1: {\n"
               "      \"command\": %2,\n"
               "      \"args\": [%3]\n"
               "    }\n"
               "  }\n"
               "}")
        .arg(Quoted(kServer), Quoted(setup_.command.value(0)), args.join(QStringLiteral(", ")));
}

QStringList StudioMcpController::tools() const {
    QStringList names;
    for (const StudioMcpTool& tool : setup_.tools) names << tool.name;
    return names;
}

void StudioMcpController::dismiss() {
    added_.clear();
    error_.clear();
    emit changed();
}

void StudioMcpController::add(const QString& name) {
    const auto found = std::ranges::find(setup_.tools, name, &StudioMcpTool::name);
    if (process_ != nullptr || found == setup_.tools.end()) return;
    error_.clear();
    process_ = new QProcess(this);
    QProcess* process = process_;
    QStringList environment;
    for (const std::string& entry : instance::this_launch(0, nullptr).environment) environment << ToQString(entry);
    if (!setup_.path.isEmpty()) {
        environment.removeIf([](const QString& entry) { return entry.startsWith(QStringLiteral("PATH=")); });
        environment << QStringLiteral("PATH=") + setup_.path;
    }
    process->setEnvironment(environment);
    process->setWorkingDirectory(QDir::homePath());
    process->setProcessChannelMode(QProcess::MergedChannels);
    process->setStandardInputFile(QProcess::nullDevice());
    connect(process, &QProcess::finished, this, [this, process, name](int code, QProcess::ExitStatus status) {
        if (status == QProcess::NormalExit && code == 0) return Finish(name, QString());
        const QString said = QString::fromUtf8(process->readAll()).trimmed();
        Finish(name, said.isEmpty() ? tr("%1 didn't answer").arg(name) : said);
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, name](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) Finish(name, process->errorString());
    });
    QTimer::singleShot(kAddTimeoutMs, process, &QProcess::kill);
    process->start(found->program, found->add + setup_.command);
    emit changed();
}

void StudioMcpController::Finish(const QString& tool, const QString& error) {
    if (process_ != nullptr) process_->deleteLater();
    process_ = nullptr;
    if (error.isEmpty() && !added_.contains(tool)) added_ << tool;
    error_ = error;
    emit changed();
}

}
