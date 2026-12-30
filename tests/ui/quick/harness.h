// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QStringList>

#include <memory>
#include <optional>

#include "bridge/backend.h"
#include "nightcap/instance/instance_lock.h"
#include "support/scratch.h"

namespace nightcap::ui::testing {

class Harness : public QObject {
    Q_OBJECT
    Q_PROPERTY(nightcap::ui::Backend* backend READ backend CONSTANT)
    Q_PROPERTY(QStringList warnings READ warnings NOTIFY warningsChanged)

public:
    explicit Harness(QQmlEngine* engine);
    ~Harness() override;

    Backend* backend() const { return backend_.get(); }
    QStringList warnings() const { return warnings_; }

    Q_INVOKABLE nightcap::ui::SettingItem* item(const QString& key) const;
    Q_INVOKABLE nightcap::ui::SettingItem* first(int kind) const;
    Q_INVOKABLE nightcap::ui::SettingItem* inactive() const;
    Q_INVOKABLE QStringList unnamed(QQuickItem* root) const;
    Q_INVOKABLE QString nameOf(QQuickItem* item) const;
    Q_INVOKABLE void settle() const;
    // Down and up in the item's window. QtTest's own key events carry no scan code.
    Q_INVOKABLE void press(QQuickItem* item, int key, quint32 native_scan_code) const;
    // Whether the desktop can blur behind the window, as the launcher sees it on its next activation.
    Q_INVOKABLE void allowDesktopBlur(bool allowed);
    // A solid orange PNG in the scratch folder, for a background.
    Q_INVOKABLE QString picture() const;
    // A stand-in updater answers Nightcap's check: `latest`, which the Fedora package can't install by itself.
    Q_INVOKABLE void offerNightcap(const QString& latest, bool newer);
    Q_INVOKABLE void failNightcapCheck();
    // Roblox installed as 0.748.0.1, assessed as `answer`; an empty answer takes both away again.
    Q_INVOKABLE void offerRoblox(const QString& answer);
    // A stand-in updater installs Studio until finishStudio.
    Q_INVOKABLE void installStudio();
    Q_INVOKABLE void finishStudio();
    // Studio installed as 0.751.0.1, and `answer` from its stand-in updater.
    Q_INVOKABLE void offerStudio(const QString& answer);
    // Studio installed as 0.751.0.1 and its lock held as a running Studio holds it, until closeStudio.
    Q_INVOKABLE void openStudio();
    Q_INVOKABLE void closeStudio();
    Q_INVOKABLE void removeStudio();
    // A stand-in `nightcap` that notes what it was run with, until switched off.
    Q_INVOKABLE void recordLaunches(bool on);
    // The last run's arguments, joined by spaces.
    Q_INVOKABLE QString launched() const;

signals:
    void warningsChanged();

private:
    void Note(const QList<QQmlError>& errors);

    test_support::ScratchDir scratch_;
    std::unique_ptr<Backend> backend_;
    std::optional<instance::InstanceLock> studio_lock_;
    QStringList warnings_;
};

class Setup : public QObject {
    Q_OBJECT

public slots:
    void qmlEngineAvailable(QQmlEngine* engine);
};

}
