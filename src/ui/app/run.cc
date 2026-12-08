// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/run.h"

#include <unistd.h>

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQmlApplicationEngine>

#include <cstdio>
#include <memory>

#include "app/dialog_session.h"
#include "app/identity.h"
#include "app/packet_channel.h"
#if NIGHTCAP_UI_HAS_GPUS
#include "nightcap/settings/vulkan_gpus.h"
#endif

namespace nightcap::ui {
namespace {

QString DialogComponent(Mode mode) {
    switch (mode) {
    case Mode::kWarning: return QStringLiteral("WarningDialog");
    case Mode::kProgress: return QStringLiteral("ProgressDialog");
    case Mode::kAlert: return QStringLiteral("AlertDialog");
    default: return QStringLiteral("FailureDialog");
    }
}

}

int RunGpuList() {
#if NIGHTCAP_UI_HAS_GPUS
    return settings::PrintGpuList(stdout) == 0 ? 0 : kExitFailed;
#else
    std::fputs("this launcher was built without the GPU list\n", stderr);
    return kExitFailed;
#endif
}

int RunDialog(const Arguments& arguments, int& argc, char** argv) {
    QElapsedTimer started;
    started.start();
    ChooseRenderer();
    ChoosePlatformTheme();
    QGuiApplication application(argc, argv);
    ApplyIdentity(application);
    QGuiApplication::setQuitOnLastWindowClosed(false);

    DialogSession session(arguments);
    QObject::connect(
        &session, &DialogSession::finished, &application, [](int code) { QCoreApplication::exit(code); },
        Qt::QueuedConnection);
    std::unique_ptr<PacketChannel> channel;
    if (arguments.reads_packets()) {
        channel = std::make_unique<PacketChannel>(STDIN_FILENO);
        QObject::connect(channel.get(), &PacketChannel::packet, &session, &DialogSession::OnPacket);
        QObject::connect(channel.get(), &PacketChannel::closed, &session, &DialogSession::OnClosed);
    }

    QQmlApplicationEngine engine;
    engine.setInitialProperties({{QStringLiteral("session"), QVariant::fromValue(&session)}});
    engine.loadFromModule("Nightcap", DialogComponent(arguments.mode));
    if (engine.rootObjects().isEmpty()) {
        std::fprintf(stderr, "[dialog] cannot load the dialog window\n");
        return kExitFailed;
    }
    ReportFirstFrame(engine.rootObjects().constFirst(), started);
    session.Start();
    return QCoreApplication::exec();
}

}
