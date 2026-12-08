// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/launch_controller.h"

#include <QTimer>

#include <unistd.h>

#include <string_view>

#include "bridge/value_convert.h"
#include "nightcap/instance/spawn.h"
#include "nightcap/runtime/helper_program.h"

namespace nightcap::ui {

LaunchController::LaunchController(std::filesystem::path program, QObject* parent)
    : QObject(parent), program_(std::move(program)) {}

void LaunchController::play(bool vr) {
    if (starting_ || (vr && !vr_missing_.isEmpty())) return;
    // Without --play a plain `nightcap` would open this window again.
    std::vector<std::string> arguments{"--play"};
    if (vr) arguments.emplace_back("--vr");
    Start(std::move(arguments));
}

void LaunchController::open(const QString& link) {
    if (starting_ || link.isEmpty()) return;
    Start({link.toStdString()});
}

void LaunchController::Join(std::vector<std::string> arguments) {
    if (starting_ || arguments.empty()) return;
    Start(std::move(arguments));
}

void LaunchController::Start(std::vector<std::string> arguments) {
    error_.clear();
    if (program_.empty()) {
        error_ = tr("Nightcap's game program wasn't found next to the launcher");
        emit changed();
        return;
    }
    // The launcher inherits the desktop entry's environment and network, so the game starts as it would from there.
    instance::LaunchCommand command{program_, {program_.string()}, {}, {}};
    const std::string_view marker = runtime::kFromLauncherVariable;
    for (char* const* entry = environ; *entry != nullptr; ++entry) {
        const std::string_view text = *entry;
        if (!(text.starts_with(marker) && text.size() > marker.size() && text[marker.size()] == '=')) {
            command.environment.emplace_back(text);
        }
    }
    command.environment.push_back(std::string(marker) + "=1");
    for (std::string& argument : arguments) command.arguments.push_back(std::move(argument));
    if (const Result<void> started = instance::spawn_detached(command); !started) {
        error_ = tr("Nightcap didn't start: %1").arg(ToQString(started.error().message));
        emit changed();
        return;
    }
    starting_ = true;
    const int launch = ++launch_count_;
    emit changed();
    emit launched();
    QTimer::singleShot(settle_, this, [this, launch] {
        if (launch == launch_count_) Settle();
    });
}

void LaunchController::Shown() {
    if (!starting_) return;
    emit shown();
    Settle();
}

void LaunchController::Settle() {
    if (!starting_) return;
    starting_ = false;
    emit changed();
}

void LaunchController::SetVrMissing(const QString& reason) {
    if (reason == vr_missing_) return;
    vr_missing_ = reason;
    emit changed();
}

void LaunchController::dismissError() {
    error_.clear();
    emit changed();
}

}
