// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <functional>

class QWindow;

namespace nightcap::ui {

class Desktop : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")

public:
    using Opener = std::function<bool(const QUrl&)>;
    using ClipboardOwner = std::function<bool()>;

    explicit Desktop(QObject* parent = nullptr);

    void set_opener(Opener opener) { opener_ = std::move(opener); }
    void set_clipboard_owner(ClipboardOwner owner) { owner_ = std::move(owner); }
    bool ownsClipboard() const { return owner_(); }

    Q_INVOKABLE bool openUrl(const QUrl& url);
    Q_INVOKABLE bool openFolder(const QString& path);
    Q_INVOKABLE bool showInFolder(const QString& path);
    Q_INVOKABLE void copy(const QString& text);
    // False when the desktop has no window menu to show.
    Q_INVOKABLE bool showWindowMenu(QWindow* window);

signals:
    void failed(const QString& reason);
    void clipboardChanged();

private:
    Opener opener_;
    ClipboardOwner owner_;
};

}
