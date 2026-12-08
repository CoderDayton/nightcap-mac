// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include "bridge/config_controller.h"

namespace nightcap::ui {

class PresencePreview : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString details READ details NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString elapsed READ elapsed NOTIFY changed)
    Q_PROPERTY(QString button READ button NOTIFY changed)
    Q_PROPERTY(QStringList placeholders READ placeholders CONSTANT)
    Q_PROPERTY(QUrl logo READ logo NOTIFY changed)

public:
    explicit PresencePreview(ConfigController* config, QObject* parent = nullptr);

    QString title() const;
    QString details() const;
    QString state() const;
    QString elapsed() const;
    QString button() const;
    QStringList placeholders() const;
    // The icon Discord shows for the app in use: Roblox's while its app is picked, else Nightcap's.
    QUrl logo() const;

    static QString Render(QString text, bool named);

signals:
    void changed();

private:
    QString Text(std::string_view key) const;
    bool On(std::string_view key) const;

    ConfigController* config_;
};

}
