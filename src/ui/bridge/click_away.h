// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QPointer>
#include <QQuickWindow>
#include <QtQml/qqmlregistration.h>

namespace nightcap::ui {

class ClickAway : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickWindow* target READ target WRITE setTarget NOTIFY targetChanged)

public:
    explicit ClickAway(QObject* parent = nullptr);

    QQuickWindow* target() const { return window_; }
    void setTarget(QQuickWindow* window);

    bool eventFilter(QObject* watched, QEvent* event) override;

signals:
    void targetChanged();

private:
    QPointer<QQuickWindow> window_;
};

}
