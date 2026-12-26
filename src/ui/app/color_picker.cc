// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <sys/socket.h>
#include <unistd.h>

#include <QApplication>
#include <QColorDialog>

#include "app/identity.h"
#include "app/packet_channel.h"
#include "app/run.h"
#include "nightcap/desktop/dialog_packets.h"

namespace nightcap::ui {

int RunColorPicker(int& argc, char** argv) {
    ChoosePlatformTheme();
    QApplication application(argc, argv);
    ApplyIdentity(application);
    QGuiApplication::setQuitOnLastWindowClosed(false);

    QColorDialog dialog;
    dialog.setWindowTitle(QStringLiteral("Select Color"));
    QObject::connect(&dialog, &QColorDialog::colorSelected, &application, [&dialog](const QColor& color) {
        const bool opacity = dialog.testOption(QColorDialog::ShowAlphaChannel);
        const QByteArray packet =
            desktop::kPacketColor + color.name(opacity ? QColor::HexArgb : QColor::HexRgb).toLatin1();
        (void)::send(STDIN_FILENO, packet.constData(), static_cast<std::size_t>(packet.size()), MSG_NOSIGNAL);
    });
    QObject::connect(
        &dialog, &QDialog::finished, &application, [] { QCoreApplication::exit(kExitOk); }, Qt::QueuedConnection);

    PacketChannel channel(STDIN_FILENO);
    QObject::connect(&channel, &PacketChannel::closed, &application, &QCoreApplication::quit, Qt::QueuedConnection);
    QObject::connect(&channel, &PacketChannel::packet, &dialog, [&dialog](char kind, const QByteArray& payload) {
        if (kind == desktop::kPacketSuccess) QCoreApplication::quit();
        const QColor color = QColor::fromString(QLatin1StringView(payload));
        if (kind != desktop::kPacketColor || !color.isValid() || dialog.isVisible()) return;
        dialog.setOption(QColorDialog::ShowAlphaChannel, payload.size() == 9);
        dialog.setCurrentColor(color);
        dialog.open();
    });
    return QCoreApplication::exec();
}

}
