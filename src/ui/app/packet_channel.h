// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QObject>
#include <QSocketNotifier>

namespace nightcap::ui {

class PacketChannel : public QObject {
    Q_OBJECT

public:
    explicit PacketChannel(int descriptor, QObject* parent = nullptr);

    bool open() const { return notifier_.isEnabled(); }

signals:
    void packet(char kind, const QByteArray& payload);
    void closed();

private:
    void Read();

    int descriptor_;
    QSocketNotifier notifier_;
};

}
