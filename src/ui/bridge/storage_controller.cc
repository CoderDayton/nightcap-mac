// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/storage_controller.h"

#include <QLocale>

#include "bridge/value_convert.h"

namespace nightcap::ui {
namespace {

QString Size(std::uintmax_t bytes) { return QLocale().formattedDataSize(static_cast<qint64>(bytes)); }

}

StorageController::StorageController(settings::CachePaths paths, std::optional<instance::InstanceDir> running,
                                     Worker* worker, QObject* parent)
    : QObject(parent), paths_(std::move(paths)), running_(std::move(running)), worker_(worker) {}

QString StorageController::usage() const {
    if (busy_) return tr("Clearing…");
    if (!measured_) return tr("Measuring…");
    return bytes_ == 0 ? tr("Nothing to clear") : tr("Using %1").arg(Size(bytes_));
}

void StorageController::measure() {
    if (measuring_) return;
    measuring_ = true;
    worker_->Run(
        this, [paths = paths_](std::stop_token) { return settings::CacheBytes(paths); },
        [this](std::uintmax_t bytes) {
            measuring_ = false;
            measured_ = true;
            bytes_ = bytes;
            emit changed();
        },
        OnQuit::kCancel);
}

void StorageController::clear() {
    if (busy_) return;
    busy_ = true;
    message_.clear();
    error_.clear();
    emit changed();
    worker_->Run(
        this, [paths = paths_, running = running_](std::stop_token) { return settings::ClearCache(paths, running); },
        [this](Result<settings::CacheClear> result) {
            busy_ = false;
            if (!result) {
                error_ = tr("Cannot clear the Roblox cache: %1").arg(ToQString(result.error().message));
            } else if (result->status == settings::CacheClearStatus::kCleared) {
                message_ = tr("Cleared %1 of Roblox cache").arg(Size(result->bytes));
                bytes_ = 0;
            } else {
                error_ = tr("Close Roblox and Roblox Studio, or wait for the other clear to finish, then try again.");
            }
            emit changed();
            if (!error_.isEmpty()) measure();
        });
}

void StorageController::dismiss() {
    message_.clear();
    error_.clear();
    emit changed();
}

}
