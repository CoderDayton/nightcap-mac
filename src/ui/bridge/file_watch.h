// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <filesystem>
#include <vector>

namespace nightcap::ui {

class FileWatch : public QObject {
    Q_OBJECT

public:
    static constexpr int kSettleMs = 150;

    explicit FileWatch(const std::vector<std::filesystem::path>& files, QObject* parent = nullptr);

signals:
    void changed();

private:
    void Arm();

    QStringList files_;
    QStringList folders_;
    QFileSystemWatcher watcher_;
    QTimer settle_;
};

}
