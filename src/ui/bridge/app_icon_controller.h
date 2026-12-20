// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <string>

namespace nightcap::ui {

// Swaps the icon the desktop shows for one side's entry, the Player's or
// Studio's. The packages install the default; another choice goes in the user's
// own hicolor theme, which desktops search before the system's, and choosing the
// default removes it again.
class AppIconController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(QVariantList choices READ choices CONSTANT)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    // The chosen icon as an image URL, for the launcher's own pages.
    Q_PROPERTY(QString source READ source NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    // `theme_root` is the user's hicolor folder; `choice_file` remembers the pick.
    // `default_source` must match what the package installs under `icon_name`.
    AppIconController(std::filesystem::path theme_root, std::filesystem::path choice_file, std::string icon_name,
                      QString default_source, QObject* parent = nullptr);

    QVariantList choices() const;
    QString current() const { return current_; }
    QString source() const;
    QString error() const { return error_; }

    // An AppImage's menu entry has no package icon to fall back to: while
    // `entry` exists, the default puts `icon` back instead of leaving none.
    void KeepDefaultFor(std::filesystem::path entry, std::filesystem::path icon);

    Q_INVOKABLE bool choose(const QString& id);
    Q_INVOKABLE void dismiss();

signals:
    void changed();
    void applied(const QString& status);

private:
    bool Install(const QString& source);
    void Remove();
    QString Source(const QString& id) const;
    std::string FileName(const char* extension) const { return icon_name_ + extension; }

    std::filesystem::path theme_root_;
    std::filesystem::path choice_file_;
    std::filesystem::path default_entry_;
    std::filesystem::path default_icon_;
    std::string icon_name_;
    QString default_source_;
    QString current_;
    QString error_;
};

}
