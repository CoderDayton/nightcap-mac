// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/tray.h"

#include <QApplication>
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

Tray::Tray(Backend* backend, SettingsApp* app, QObject* parent)
    : QObject(parent), backend_(backend), app_(app), available_(&QSystemTrayIcon::isSystemTrayAvailable) {
    if (app_->window() != nullptr) app_->window()->installEventFilter(this);
    menu_.addAction(tr("&Open Launcher"), this, [this] { app_->Raise(); });
    menu_.addSeparator();
    location_ = menu_.addAction(tr("&Show Server Location"), this, [this] { backend_->restart()->showLocation(); });
    copy_ = menu_.addAction(tr("&Copy Server Link"), this, &Tray::CopyLink);
    rejoin_ = menu_.addAction(tr("&Rejoin Last Server"), this, [this] { backend_->servers()->rejoin(0); });
    menu_.addSeparator();
    close_game_ = menu_.addAction(tr("Close &Game"), this, [this] { backend_->restart()->stop(); });
    menu_.addAction(tr("Close &Launcher"), this, &Tray::CloseLauncher);
    connect(&menu_, &QMenu::aboutToShow, this, [this] {
        backend_->config()->refresh();
        backend_->restart()->probe();
        backend_->servers()->load();
        Sync();
    });
    connect(backend_->servers(), &ServersController::changed, this, &Tray::Sync);
    connect(backend_->restart(), &RestartController::changed, this, &Tray::Sync);
    connect(backend_->launch(), &LaunchController::changed, this, &Tray::Sync);
    Sync();
}

// The icon goes before the menu it holds.
Tray::~Tray() { delete icon_; }

bool Tray::Show() {
    if (!available_()) return false;
    if (icon_ == nullptr) {
        icon_ = new QSystemTrayIcon(QApplication::windowIcon(), this);
        icon_->setToolTip(QApplication::applicationDisplayName());
        icon_->setContextMenu(&menu_);
        connect(icon_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger) app_->Raise();
        });
        icon_->show();
    }
    return true;
}

bool Tray::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::Close) return false;
    // Main.qml marks a real quit; any other close during a game only puts the launcher away.
    if (!watched->property("quitting").toBool() && KeepsLauncher() && Show()) {
        backend_->config()->flush();
        app_->window()->hide();
        event->ignore();
        return true;
    }
    // A shown tray icon stops Qt quitting by itself, so quit once Main.qml has let the window go.
    QTimer::singleShot(0, this, [this] {
        if (!app_->window()->isVisible()) QCoreApplication::quit();
    });
    return false;
}

bool Tray::KeepsLauncher() const {
    return backend_->afterPlay() == QLatin1String("minimize") &&
           (backend_->restart()->running() || backend_->launch()->starting());
}

void Tray::Sync() {
    const RestartController* game = backend_->restart();
    location_->setEnabled(game->state() == settings::RunningState::kRunning && !game->stopping() &&
                          backend_->showsServerLocation());
    copy_->setEnabled(!backend_->servers()->lastInviteLink().isEmpty());
    rejoin_->setEnabled(!game->running() && !backend_->launch()->starting() &&
                        backend_->servers()->list()->count() > 0);
    close_game_->setEnabled(game->running() && !game->stopping());
}

void Tray::CopyLink() {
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

void Tray::CloseLauncher() {
    QQuickWindow* window = app_->window();
    // Main.qml may refuse, to ask about unsaved flags or a running update; the question is in the window.
    if (window != nullptr) {
        window->setProperty("quitting", true);
        if (!window->close()) {
            app_->Raise();
            return;
        }
    }
    // Closing a window that is already hidden does not quit by itself.
    QCoreApplication::quit();
}

}
