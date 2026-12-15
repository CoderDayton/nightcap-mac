// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QPointer>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

#include "bridge/background_controller.h"

namespace nightcap::ui {

// Draws the background controller's frame behind the whole window. Painted rather than a texture node so it can round
// the window's corners, which the software renderer cannot clip to; it reports its size back so frames are prepared
// to fit it.
class BackdropItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(Backdrop)
    Q_PROPERTY(
        nightcap::ui::BackgroundController* controller READ controller WRITE setController NOTIFY controllerChanged)
    Q_PROPERTY(qreal radius READ radius WRITE setRadius NOTIFY radiusChanged)

public:
    explicit BackdropItem(QQuickItem* parent = nullptr);

    BackgroundController* controller() const { return controller_; }
    void setController(BackgroundController* controller);
    qreal radius() const { return radius_; }
    void setRadius(qreal radius);

    void paint(QPainter* painter) override;

signals:
    void controllerChanged();
    void radiusChanged();

protected:
    void geometryChange(const QRectF& now, const QRectF& before) override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;

private:
    void ReportSize();

    QPointer<BackgroundController> controller_;
    qreal radius_ = 0;
};

}
