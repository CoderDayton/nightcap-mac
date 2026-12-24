// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/desktop.h"

#include "app/window_menu.h"
#include "bridge/host_opener.h"

#include <QClipboard>
#include <QDBusConnection>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>

namespace nightcap::ui {

Desktop::Desktop(QObject* parent)
    : QObject(parent),
      opener_([](const QUrl& url) { return OpenInDefaultProgram(url, QDBusConnection::sessionBus()); }),
      owner_([] {
          const QClipboard* clipboard = QGuiApplication::clipboard();
          return clipboard != nullptr && clipboard->ownsClipboard();
      }) {
    if (QClipboard* clipboard = QGuiApplication::clipboard()) {
        connect(clipboard, &QClipboard::dataChanged, this, &Desktop::clipboardChanged);
    }
}

bool Desktop::openUrl(const QUrl& url) {
    if (url.isValid() && opener_(url)) return true;
    emit failed(tr("Cannot open %1").arg(url.toDisplayString()));
    return false;
}

bool Desktop::openFolder(const QString& path) {
    if (path.isEmpty() || !QDir().mkpath(path)) {
        emit failed(tr("Cannot create %1").arg(path));
        return false;
    }
    return openUrl(QUrl::fromLocalFile(path));
}

bool Desktop::showInFolder(const QString& path) { return openFolder(QFileInfo(path).absolutePath()); }

void Desktop::copy(const QString& text) {
    if (QClipboard* clipboard = QGuiApplication::clipboard()) clipboard->setText(text);
}

bool Desktop::showWindowMenu(QWindow* window) { return window != nullptr && ShowWindowMenu(*window); }

}
