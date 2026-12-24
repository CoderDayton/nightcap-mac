// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/host_opener.h"

#include <QByteArray>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDesktopServices>
#include <QFile>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <cstdio>
#include <vector>

#include "nightcap/instance/spawn.h"

namespace nightcap::ui {
namespace {

constexpr int kBusTimeoutMs = 1000;

// The portal's process id, or 0 when it isn't running.
uint PortalProcess(const QDBusConnection& bus) {
    QDBusMessage ask = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
        QStringLiteral("org.freedesktop.DBus"), QStringLiteral("GetConnectionUnixProcessID"));
    ask << QStringLiteral("org.freedesktop.portal.Desktop");
    const QDBusMessage reply = bus.call(ask, QDBus::Block, kBusTimeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) return 0;
    return reply.arguments().constFirst().toUInt();
}

QByteArray ReadProcessFile(uint process, const char* name) {
    QFile file(QStringLiteral("/proc/%1/%2").arg(process).arg(QLatin1String(name)));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool OpenDirectly(const QUrl& url) {
    const QString program = QStandardPaths::findExecutable(QStringLiteral("xdg-open"));
    if (program.isEmpty()) return false;
    instance::LaunchCommand command = instance::this_launch(0, nullptr);
    command.program = program.toStdString();
    command.arguments = {"xdg-open", url.toString(QUrl::FullyEncoded).toStdString()};
    // The launcher's own pick, from ChoosePlatformTheme.
    std::erase(command.environment, "QT_QPA_PLATFORMTHEME=xdgdesktopportal");
    if (const Result<void> started = instance::spawn_detached(command); !started) {
        std::fprintf(stderr, "[launcher] %s\n", started.error().message.c_str());
        return false;
    }
    return true;
}

}

bool PortalHasDisplay(const QDBusConnection& bus) {
    // A Flatpak can open things only through the portal, and sees other process ids.
    if (QFile::exists(QStringLiteral("/.flatpak-info"))) return true;
    const uint process = PortalProcess(bus);
    // In a container the id can belong to another program. Nix wraps the name, and Linux cuts it to 15 characters.
    if (process == 0 || !ReadProcessFile(process, "comm").contains("xdg-desktop-po")) return true;
    const QList<QByteArray> variables = ReadProcessFile(process, "environ").split('\0');
    if (variables.constFirst().isEmpty()) return true;
    return std::ranges::any_of(variables, [](const QByteArray& variable) {
        return (variable.startsWith("WAYLAND_DISPLAY=") || variable.startsWith("DISPLAY=")) && !variable.endsWith('=');
    });
}

bool OpenInDefaultProgram(const QUrl& url, const QDBusConnection& bus) {
    if (!PortalHasDisplay(bus) && OpenDirectly(url)) return true;
    return QDesktopServices::openUrl(url);
}

}
