// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QSocketNotifier>
#include <QString>
#include <QStringList>

#include <filesystem>
#include <string_view>

#include "nightcap/runtime/env.h"

namespace nightcap::ui {

class SingleInstance : public QObject {
    Q_OBJECT

public:
    enum class Role { kFirst, kSecond, kUnavailable };

    static std::filesystem::path SocketFor(const runtime::Environment& environment,
                                           const std::filesystem::path& config_root);

    explicit SingleInstance(std::filesystem::path socket, QObject* parent = nullptr);
    ~SingleInstance() override;

    // `page` ("home" or "settings") goes to the open window; an older one ignores it. `join` is a start
    // waiting for a Roblox update, as EncodePendingJoin writes it.
    Role Claim(std::string_view activation_token = {}, std::string_view page = {}, std::string_view join = {});
    void Watch();

signals:
    // `page` is empty when the launch named none, or one this window doesn't know.
    void raiseRequested(const QString& activation_token, const QString& page);
    // Comes just before raiseRequested.
    void joinRequested(const QStringList& arguments);

private:
    void OnPeer();
    void Release();

    std::filesystem::path socket_;
    int lock_ = -1;
    int server_ = -1;
    QSocketNotifier* notifier_ = nullptr;
};

}
