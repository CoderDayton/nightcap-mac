// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/file_watch.h"

#include <QFileInfo>

#include "bridge/value_convert.h"

namespace nightcap::ui {

FileWatch::FileWatch(const std::vector<std::filesystem::path>& files, QObject* parent) : QObject(parent) {
    for (const std::filesystem::path& file : files) {
        files_.append(ToQString(file));
        const QString folder = ToQString(file.parent_path());
        if (!folders_.contains(folder)) folders_.append(folder);
    }
    settle_.setSingleShot(true);
    settle_.setInterval(kSettleMs);
    connect(&settle_, &QTimer::timeout, this, &FileWatch::changed);
    const auto touched = [this] {
        Arm();
        settle_.start();
    };
    connect(&watcher_, &QFileSystemWatcher::fileChanged, this, touched);
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, touched);
    Arm();
}

void FileWatch::Arm() {
    const QStringList watched = watcher_.files() + watcher_.directories();
    QStringList wanted;
    for (const QString& path : files_ + folders_) {
        if (!watched.contains(path) && QFileInfo::exists(path)) wanted.append(path);
    }
    if (!wanted.isEmpty()) watcher_.addPaths(wanted);
}

}
