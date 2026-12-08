// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/app_info.h"

#include "bridge/value_convert.h"
#include "nightcap/runtime/build_info.h"
#include "nightcap/settings/services.h"

namespace nightcap::ui {

AppInfo::AppInfo(std::filesystem::path logs_root, Desktop* desktop, Worker* worker, QObject* parent)
    : QObject(parent), logs_root_(std::move(logs_root)), desktop_(desktop), worker_(worker) {}

QString AppInfo::version() const {
    return tr("Nightcap %1").arg(ToQString(runtime::FormatBuildVersion(runtime::CurrentBuildInfo())));
}

QString AppInfo::qtVersion() const { return QString::fromLatin1(qVersion()); }

QString AppInfo::logFolder() const { return ToQString(logs_root_); }

QString AppInfo::LastLines(const QString& text, int lines) {
    qsizetype from = text.endsWith(QLatin1Char('\n')) ? text.size() - 1 : text.size();
    for (int line = 0; line < lines && from > 0; ++line) from = text.lastIndexOf(QLatin1Char('\n'), from - 1);
    return from <= 0 ? text : text.mid(from + 1);
}

void AppInfo::copyVersion() {
    desktop_->copy(version());
    note_ = tr("Copied the version");
    error_.clear();
    emit changed();
}

void AppInfo::copyRecentLog() {
    if (busy_) return;
    busy_ = true;
    emit changed();
    worker_->Run(
        this, [root = logs_root_](std::stop_token) { return settings::LatestLogTail(root); },
        [this](Result<std::string> tail) {
            busy_ = false;
            if (tail) {
                desktop_->copy(LastLines(ToQString(*tail), kLogLines));
                note_ = tr("Copied the last %1 log lines. Paste them before closing Settings.").arg(kLogLines);
                error_.clear();
            } else {
                note_.clear();
                error_ = ToQString(tail.error().message);
            }
            emit changed();
        },
        OnQuit::kCancel);
}

void AppInfo::openLogFolder() { desktop_->openFolder(logFolder()); }

void AppInfo::dismiss() {
    note_.clear();
    error_.clear();
    emit changed();
}

}
