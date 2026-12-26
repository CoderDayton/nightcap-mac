// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <functional>

#include "nightcap/desktop/studio_entry.h"

namespace nightcap::ui {

class StudioMenuController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    // False in an AppImage that isn't in the app menu itself.
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool shown READ shown NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    // `written` gets the folder of entries after each change.
    StudioMenuController(desktop::StudioEntryPlaces places, std::function<void(const std::filesystem::path&)> written,
                         QObject* parent = nullptr);

    bool available() const { return available_; }
    bool shown() const { return shown_; }
    QString error() const { return error_; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void set(bool on);
    Q_INVOKABLE void dismiss();

signals:
    void changed();

private:
    desktop::StudioEntryPlaces places_;
    std::function<void(const std::filesystem::path&)> written_;
    bool available_ = false;
    bool shown_ = false;
    QString error_;
};

}
