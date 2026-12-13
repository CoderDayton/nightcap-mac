// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QPointer>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

namespace nightcap::ui {

// Asks the compositor to blur the desktop behind `target`, in its rounded shape. Only KWin can, through KWindowSystem;
// elsewhere, or in a build without it, this does nothing and `Available()` says so.
class DesktopBlur : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QWindow* target READ target WRITE setTarget NOTIFY changed)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(qreal radius READ radius WRITE setRadius NOTIFY changed)

public:
    explicit DesktopBlur(QObject* parent = nullptr);

    static bool Available();

    QWindow* target() const { return window_; }
    void setTarget(QWindow* window);
    bool enabled() const { return enabled_; }
    void setEnabled(bool enabled);
    qreal radius() const { return radius_; }
    void setRadius(qreal radius);

signals:
    void changed();

private:
    void Apply();

    QPointer<QWindow> window_;
    bool enabled_ = false;
    bool applied_ = false;
    qreal radius_ = 0;
};

}
