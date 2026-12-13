// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QColor>
#include <QImage>
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

#include "bridge/background_controller.h"

class QPainter;

namespace nightcap::ui {

struct GlassLayer {
    // The window-sized frosted copy, in device pixels. Without it only the tint is drawn, over whatever lies beneath.
    const QImage* frost = nullptr;
    // The card's top-left in the window in logical pixels, and the device pixels in one.
    QPointF at;
    qreal ratio = 1;
    qreal radius = 0;
    // Its alpha is the tint's strength.
    QColor tint = Qt::transparent;
    qreal edge = 0;
};

void PaintGlass(QPainter& painter, QSizeF size, const GlassLayer& layer);

// Draws straight onto the window as the software renderer draws the card, so it keeps no image of its own and its
// frost patch is wherever the card is that frame. Other renderers get the tint alone.
class GlassItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(Glass)
    Q_PROPERTY(
        nightcap::ui::BackgroundController* controller READ controller WRITE setController NOTIFY controllerChanged)
    Q_PROPERTY(qreal radius READ radius WRITE setRadius NOTIFY lookChanged)
    Q_PROPERTY(QColor tint READ tint WRITE setTint NOTIFY lookChanged)
    Q_PROPERTY(qreal edge READ edge WRITE setEdge NOTIFY lookChanged)

public:
    explicit GlassItem(QQuickItem* parent = nullptr);

    BackgroundController* controller() const { return controller_; }
    void setController(BackgroundController* controller);
    qreal radius() const { return radius_; }
    void setRadius(qreal radius);
    QColor tint() const { return tint_; }
    void setTint(const QColor& tint);
    qreal edge() const { return edge_; }
    void setEdge(qreal edge);

signals:
    void controllerChanged();
    void lookChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& now, const QRectF& before) override;

private:
    QPointer<BackgroundController> controller_;
    qreal radius_ = 0;
    QColor tint_ = Qt::transparent;
    qreal edge_ = 0;
};

}
