// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/launch_options_controller.h"

#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/runtime/launch_options.h"

namespace nightcap::ui {
namespace {

namespace rt = runtime;

constexpr const char* kOffered[] = {"gamescope", "gamemoderun", "prime-run", "obs-gamecapture"};

std::string SearchPath() {
    const char* path = std::getenv("PATH");
    return path != nullptr ? path : "";
}

std::optional<std::vector<std::string>> Words(const QString& wrapper) {
    auto words = rt::SplitCommandLine(wrapper.toStdString());
    if (!words) return std::nullopt;
    return std::move(*words);
}

QString Joined(const std::vector<std::string>& words) { return QString::fromStdString(rt::JoinCommandLine(words)); }

}

LaunchOptionsController::LaunchOptionsController(QObject* parent) : QObject(parent) {
    const std::string path = SearchPath();
    for (const char* tool : kOffered) {
        if (!rt::FindProgram(tool, path).empty()) tools_.append(QString::fromLatin1(tool));
    }
}

QVariantMap LaunchOptionsController::describe(const QString& wrapper, const QString& environment) const {
    const auto words = rt::SplitCommandLine(wrapper.toStdString());
    if (!words) {
        return {
            {"command", QString()},
            {"error", tr("It can't start: %1").arg(QString::fromStdString(words.error()))},
            {"present", QStringList()}};
    }
    const std::vector<std::string> command = rt::WrapCommand(*words, std::vector<std::string>{"nightcap"});
    QString error;
    if (!words->empty() && command.front() != "nightcap" && rt::FindProgram(command.front(), SearchPath()).empty()) {
        error = tr("%1 isn't installed, so the game starts without the wrapper")
                    .arg(QString::fromStdString(command.front()));
    }
    QStringList present;
    for (const char* tool : kOffered) {
        if (rt::HasProgram(*words, tool)) present.append(QString::fromLatin1(tool));
    }
    // As a shell would run it: assignments first, values quoted on their own.
    QStringList line;
    for (const rt::LaunchVariable& variable : rt::ParseLaunchVariables(environment.toStdString())) {
        if (!variable.enabled) continue;
        const std::vector<std::string> value{variable.value};
        line.append(QString::fromStdString(variable.name) + QLatin1Char('=') +
                    (variable.value.empty() ? QString() : Joined(value)));
    }
    line.append(Joined(command));
    return {{"command", line.join(QLatin1Char(' '))}, {"error", error}, {"present", present}};
}

QString LaunchOptionsController::withTool(const QString& wrapper, const QString& tool, bool on) const {
    const auto words = Words(wrapper);
    return words ? Joined(rt::WithProgram(*words, tool.toStdString(), on)) : wrapper;
}

QVariantMap LaunchOptionsController::gamescope(const QString& wrapper) const {
    const auto words = Words(wrapper);
    const std::optional<rt::GamescopeOptions> options = words ? rt::ReadGamescope(*words) : std::nullopt;
    const rt::GamescopeOptions shown = options.value_or(rt::GamescopeOptions{});
    return {
        {"present", options.has_value()},
        {"width", shown.width},
        {"height", shown.height},
        {"outputWidth", shown.output_width},
        {"outputHeight", shown.output_height},
        {"scaler", QString::fromStdString(shown.scaler)},
        {"fullscreen", options ? shown.fullscreen : true}};
}

QString LaunchOptionsController::withGamescope(const QString& wrapper, const QVariantMap& options) const {
    const auto words = Words(wrapper);
    if (!words) return wrapper;
    std::optional<rt::GamescopeOptions> wanted;
    if (!options.isEmpty()) {
        wanted.emplace();
        wanted->width = options.value("width").toInt();
        wanted->height = options.value("height").toInt();
        wanted->output_width = options.value("outputWidth").toInt();
        wanted->output_height = options.value("outputHeight").toInt();
        wanted->scaler = options.value("scaler").toString().toStdString();
        wanted->fullscreen = options.value("fullscreen").toBool();
    }
    return Joined(rt::WithGamescope(*words, wanted));
}

QVariantList LaunchOptionsController::variables(const QString& text) const {
    QVariantList rows;
    for (const rt::LaunchVariable& variable : rt::ParseLaunchVariables(text.toStdString())) {
        rows.append(QVariantMap{
            {"name", QString::fromStdString(variable.name)},
            {"value", QString::fromStdString(variable.value)},
            {"enabled", variable.enabled},
            {"managed", rt::IsManagedVariable(variable.name)}});
    }
    return rows;
}

QString LaunchOptionsController::problems(const QString& text) const {
    std::vector<std::string> problems;
    rt::ParseLaunchVariables(text.toStdString(), &problems);
    if (problems.empty()) return {};
    return tr("In config.yaml, %1, so the game doesn't get it.").arg(QString::fromStdString(problems.front()));
}

QString LaunchOptionsController::withVariable(const QString& text, int index, const QString& name, const QString& value,
                                              bool enabled) const {
    QString flat = value;
    flat.replace(QLatin1Char('\n'), QLatin1Char(' ')).remove(QLatin1Char('\r'));
    rt::LaunchVariable variable{name.trimmed().toStdString(), flat.toStdString(), enabled};
    if (!rt::IsVariableName(variable.name)) return text;
    return QString::fromStdString(rt::EditLaunchVariables(text.toStdString(), index, variable));
}

QString LaunchOptionsController::withoutVariable(const QString& text, int index) const {
    if (index < 0) return text;
    return QString::fromStdString(rt::EditLaunchVariables(text.toStdString(), index, std::nullopt));
}

QString LaunchOptionsController::checkName(const QString& name) const {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) return tr("Give the variable a name");
    if (!rt::IsVariableName(trimmed.toStdString())) {
        return tr("Use letters, digits and _, and don't start with a digit");
    }
    return {};
}

bool LaunchOptionsController::managed(const QString& name) const {
    return rt::IsManagedVariable(name.trimmed().toStdString());
}

}
