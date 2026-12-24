// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Takes the desktop portal's name on the session bus and holds it until killed.

#include <QCoreApplication>
#include <QDBusConnection>

#include <cstdio>

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    if (!QDBusConnection::sessionBus().registerService(QStringLiteral("org.freedesktop.portal.Desktop"))) return 1;
    std::puts("ready");
    std::fflush(stdout);
    return QCoreApplication::exec();
}
