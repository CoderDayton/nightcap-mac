// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <string>
#include <vector>

#include "nightcap/desktop/link_handler.h"

namespace nightcap::ui {

struct LinkPlaces {
    // mimeapps.list files in the spec's lookup order, and the user's own.
    std::vector<std::filesystem::path> lookup;
    std::filesystem::path user_file;
    std::vector<std::filesystem::path> application_dirs;
    // Nightcap's desktop entries, the AppImage's first; the first that exists is the one links name.
    // In the Flatpak, only once kFlatpakLinksGrant shares the desktop's mimeapps.list.
    std::vector<std::filesystem::path> entries;
    // "package", "appimage" or "flatpak": what the card says when there's no entry to switch.
    std::string install = "package";
};

// The same places with Studio's entries, which place files open.
LinkPlaces PlaceFilePlaces(LinkPlaces places);

class LinksController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool handled READ handled NOTIFY changed)
    // The app links open with now when it isn't Nightcap; empty when none is set.
    Q_PROPERTY(QString other READ other NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString install READ install CONSTANT)
    // The command that lets the Flatpak switch links; empty elsewhere.
    Q_PROPERTY(QString grant READ grant CONSTANT)

public:
    explicit LinksController(LinkPlaces places, QObject* parent = nullptr,
                             desktop::LinkKind kind = desktop::LinkKind::kJoin);

    bool available() const { return !entry_.empty(); }
    bool handled() const { return handled_; }
    QString other() const { return other_; }
    QString error() const { return error_; }
    QString install() const { return QString::fromStdString(places_.install); }
    QString grant() const;

    // Nothing is read until the card first asks; after that, every window activation re-reads.
    Q_INVOKABLE void refresh();
    void Recheck();
    Q_INVOKABLE void set(bool on);
    Q_INVOKABLE void dismiss();

signals:
    void changed();

private:
    LinkPlaces places_;
    desktop::LinkKind kind_;
    std::string entry_;
    bool handled_ = false;
    bool shown_ = false;
    QString other_;
    QString error_;
};

}
