// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/studio_mcp_controller.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <string>
#include <utility>

#include "bridge/value_convert.h"
#include "nightcap/desktop/app_menu.h"
#include "nightcap/instance/spawn.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::ui {
namespace {

constexpr int kToolTimeoutMs = 30'000;
const QString kServer = QStringLiteral("robloxstudio");
// Per-user install folders that a shell adds to PATH and a desktop session often doesn't.
constexpr const char* kUserFolders[] = {".local/bin", ".bun/bin", ".npm-global/bin", ".claude/local"};

QString Quoted(const QString& text) {
    const QByteArray array = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(array.mid(1, array.size() - 2));
}

bool Lists(const StudioMcpTool& tool) {
    const std::string text = runtime::ReadTextFile(tool.settings, true).text;
    if (tool.settings.extension() == ".toml") {
        static const QRegularExpression table(QStringLiteral(R"(^[ \t]*\[mcp_servers\."?robloxstudio"?\])"),
                                              QRegularExpression::MultilineOption);
        return table.match(QString::fromStdString(text)).hasMatch();
    }
    const QJsonDocument json = QJsonDocument::fromJson(QByteArray::fromStdString(text));
    return json[QStringLiteral("mcpServers")][kServer].isObject();
}

}

StudioMcpSetup StudioMcpSetup::Find(const runtime::Environment& environment,
                                    const std::filesystem::path& game_program) {
    const QStringList path = ToQString(environment.GetOr("PATH", "")).split(u':', Qt::SkipEmptyParts);
    const std::filesystem::path home = environment.GetOr("HOME", "");
    QStringList user;
    if (!home.empty()) {
        for (const char* folder : kUserFolders) user << ToQString((home / folder).string());
    }
    const auto find = [](const QString& name, const QStringList& folders) {
        return folders.isEmpty() ? QString() : QStandardPaths::findExecutable(name, folders);
    };
    const auto folder = [&](const char* variable, const char* under_home) {
        const std::filesystem::path set = environment.GetOr(variable, "");
        return set.empty() ? home / under_home : set;
    };
    const std::filesystem::path claude = environment.GetOr("CLAUDE_CONFIG_DIR", "");
    const std::filesystem::path codex = folder("CODEX_HOME", ".codex");
    const QList<StudioMcpTool> known{
        {.name = QStringLiteral("Claude Code"),
         .program = QStringLiteral("claude"),
         .add =
             {QStringLiteral("mcp"), QStringLiteral("add"), QStringLiteral("--scope"), QStringLiteral("user"), kServer,
              QStringLiteral("--")},
         .remove =
             {QStringLiteral("mcp"), QStringLiteral("remove"), QStringLiteral("--scope"), QStringLiteral("user"),
              kServer},
         .settings = {(claude.empty() ? home : claude) / ".claude.json"}},
        {.name = QStringLiteral("Codex"),
         .program = QStringLiteral("codex"),
         .add = {QStringLiteral("mcp"), QStringLiteral("add"), kServer, QStringLiteral("--")},
         .remove = {QStringLiteral("mcp"), QStringLiteral("remove"), kServer},
         .settings = {codex / "config.toml"}}};
    StudioMcpSetup setup;
    setup.path = (path + user).join(u':');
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

QStringList StudioMcpController::tools() const {
    QStringList names;
    for (const StudioMcpTool& tool : setup_.tools) names << tool.name;
    return names;
}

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

void StudioMcpController::refresh() {
    added_.clear();
    for (const StudioMcpTool& tool : setup_.tools) {
        if (Lists(tool)) added_ << tool.name;
    }
    emit changed();
}

void StudioMcpController::add(const QString& name) {
    if (const StudioMcpTool* tool = Ready(name)) Run(*tool, tool->add + setup_.command);
}

void StudioMcpController::remove(const QString& name) {
    if (const StudioMcpTool* tool = Ready(name)) Run(*tool, tool->remove);
}

void StudioMcpController::dismiss() {
    touched_.clear();
    error_.clear();
    emit changed();
}

// The tool to change now, or nothing while another change runs.
const StudioMcpTool* StudioMcpController::Ready(const QString& name) {
    const auto found = std::ranges::find(setup_.tools, name, &StudioMcpTool::name);
    if (!busy_.isEmpty() || found == setup_.tools.end()) return nullptr;
    error_.clear();
    return &*found;
}

void StudioMcpController::Run(const StudioMcpTool& tool, const QStringList& arguments) {
    const QString name = tool.name;
    busy_ = name;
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
    QTimer::singleShot(kToolTimeoutMs, process, &QProcess::kill);
    process->start(tool.program, arguments);
    emit changed();
}

void StudioMcpController::Finish(const QString& name, const QString& error) {
    if (process_ != nullptr) process_->deleteLater();
    process_ = nullptr;
    busy_.clear();
    if (error.isEmpty() && !touched_.contains(name)) touched_ << name;
    error_ = error;
    refresh();
}

}
