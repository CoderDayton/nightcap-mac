// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/after_play.h"

#include <QApplication>
#include <QMenu>
#include <QQuickWindow>
#include <QSystemTrayIcon>
#include <QTimer>

#include <chrono>

#include "app/settings_app.h"
#include "bridge/backend.h"

namespace nightcap::ui {

namespace {

// Long enough for the desktop to turn a copy down.
constexpr std::chrono::milliseconds kCopySettles{300};

}

AfterPlay::AfterPlay(Backend* backend, SettingsApp* app, QObject* parent)
    : QObject(parent), backend_(backend), app_(app) {
    connect(backend_, &Backend::gameShown, this, &AfterPlay::OnGameShown);
    connect(backend_, &Backend::gameEnded, this, [this] { app_->Raise(); });
}

AfterPlay::~AfterPlay() = default;

void AfterPlay::OnGameShown(const QString& action) {
    QQuickWindow* window = app_->window();
    if (window == nullptr) return;
    if (action == QLatin1String("close")) {
        // Through Main.qml's onClosing, so unsaved flags and a running update still ask first.
        window->close();
    } else if (action == QLatin1String("minimize")) {
        if (QSystemTrayIcon::isSystemTrayAvailable()) {
            HideToTray();
        } else {
            window->showMinimized();
        }
    }
}

void AfterPlay::HideToTray() {
    if (tray_ == nullptr) {
        menu_ = std::make_unique<QMenu>();
        menu_->addAction(tr("Open launcher"), this, [this] { app_->Raise(); });
        rejoin_ = menu_->addAction(tr("Rejoin last server"), this, [this] { backend_->servers()->rejoin(0); });
        copy_ = menu_->addAction(tr("Copy last server link"), this, &AfterPlay::CopyLastLink);
        stop_ = menu_->addAction(tr("Stop game"), this, [this] { backend_->restart()->stop(); });
        connect(menu_.get(), &QMenu::aboutToShow, this, [this] {
            SyncMenu();
            backend_->restart()->probe();
            // The game adds servers while the launcher is hidden.
            backend_->servers()->load();
        });
        connect(backend_->servers(), &ServersController::changed, this, &AfterPlay::SyncMenu);
        connect(backend_->restart(), &RestartController::changed, this, &AfterPlay::SyncMenu);
        connect(backend_->launch(), &LaunchController::changed, this, &AfterPlay::SyncMenu);
        tray_ = new QSystemTrayIcon(QApplication::windowIcon(), this);
        tray_->setToolTip(QApplication::applicationDisplayName());
        tray_->setContextMenu(menu_.get());
        connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger) app_->Raise();
        });
        // The icon stands in for the window only while the window is away.
        connect(app_->window(), &QWindow::visibleChanged, this, [this](bool visible) {
            if (visible) tray_->hide();
        });
    }
    SyncMenu();
    tray_->show();
    app_->window()->hide();
}

void AfterPlay::SyncMenu() {
    if (tray_ == nullptr) return;
    const RestartController* game = backend_->restart();
    stop_->setEnabled(game->running() && !game->stopping());
    // While the game runs, a join would go to it; the last server is the one it may already be in.
    rejoin_->setEnabled(!game->running() && !backend_->launch()->starting() &&
                        backend_->servers()->list()->count() > 0);
    copy_->setEnabled(!backend_->servers()->lastInviteLink().isEmpty());
}

void AfterPlay::CopyLastLink() {
    const QString link = backend_->servers()->lastInviteLink();
    if (link.isEmpty()) return;
    backend_->desktop()->copy(link);
    // Wayland cancels a copy from a window without focus once another app has copied something.
    QTimer::singleShot(kCopySettles, this, [this] {
        if (backend_->desktop()->ownsClipboard()) return;
        app_->Raise(QString(), QStringLiteral("servers"));
        backend_->say(tr("Your desktop blocked the copy. Copy the link here."));
    });
}

}
