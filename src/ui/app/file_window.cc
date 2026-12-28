// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <sys/socket.h>
#include <unistd.h>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>

#include "app/identity.h"
#include "app/packet_channel.h"
#include "app/run.h"
#include "nightcap/desktop/dialog_packets.h"

namespace nightcap::ui {
namespace {

void ChooseKind(QFileDialog& dialog, const QByteArray& kind) {
    if (kind == "save") {
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setFileMode(QFileDialog::AnyFile);
    } else if (kind == "folder") {
        dialog.setFileMode(QFileDialog::Directory);
        dialog.setOption(QFileDialog::ShowDirsOnly);
    } else {
        dialog.setFileMode(kind == "many" ? QFileDialog::ExistingFiles : QFileDialog::ExistingFile);
    }
}

void StartAt(QFileDialog& dialog, const QString& location) {
    if (location.isEmpty()) {
        dialog.setDirectory(QDir::homePath());
    } else if (location.endsWith(QLatin1Char('/'))) {
        dialog.setDirectory(location);
    } else {
        dialog.selectFile(QDir::home().absoluteFilePath(location));
    }
}

}

int RunFileWindow(int& argc, char** argv) {
    ChoosePlatformTheme();
    QApplication application(argc, argv);
    ApplyIdentity(application);
    QGuiApplication::setQuitOnLastWindowClosed(false);

    // Qt's own window: this one is for desktops that have none.
    QFileDialog dialog;
    dialog.setOption(QFileDialog::DontUseNativeDialog);
    QObject::connect(&dialog, &QFileDialog::filesSelected, &application, [](const QStringList& files) {
        for (const QString& file : files) {
            const QByteArray packet = desktop::kPacketFile + QFile::encodeName(file);
            (void)::send(STDIN_FILENO, packet.constData(), static_cast<std::size_t>(packet.size()), MSG_NOSIGNAL);
        }
    });
    QObject::connect(
        &dialog, &QDialog::finished, &application, [] { QCoreApplication::exit(kExitOk); }, Qt::QueuedConnection);

    QString accept, location;
    QStringList types;
    PacketChannel channel(STDIN_FILENO);
    QObject::connect(&channel, &PacketChannel::closed, &application, &QCoreApplication::quit, Qt::QueuedConnection);
    QObject::connect(&channel, &PacketChannel::packet, &dialog, [&](char kind, const QByteArray& payload) {
        if (kind == desktop::kPacketSuccess) QCoreApplication::quit();
        if (dialog.isVisible()) return;
        if (kind == desktop::kPacketHeading) dialog.setWindowTitle(QString::fromUtf8(payload));
        if (kind == desktop::kPacketButton) accept = QString::fromUtf8(payload);
        if (kind == desktop::kPacketFile) location = QFile::decodeName(payload);
        if (kind == desktop::kPacketFileType) types.append(QString::fromUtf8(payload));
        if (kind != desktop::kPacketFileKind) return;
        ChooseKind(dialog, payload);
        if (!types.isEmpty()) dialog.setNameFilters(types);
        if (!accept.isEmpty()) dialog.setLabelText(QFileDialog::Accept, accept);
        StartAt(dialog, location);
        dialog.open();
    });
    return QCoreApplication::exec();
}

}
