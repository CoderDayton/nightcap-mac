// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/backdrop_item.h"

#include <QPainter>
#include <QPainterPath>
#include <QQuickWindow>

#include <cmath>

namespace nightcap::ui {

BackdropItem::BackdropItem(QQuickItem* parent) : QQuickPaintedItem(parent) { setAntialiasing(true); }

void BackdropItem::setController(BackgroundController* controller) {
    if (controller_ == controller) return;
    if (controller_ != nullptr) disconnect(controller_, nullptr, this, nullptr);
    controller_ = controller;
    if (controller_ != nullptr) {
        connect(controller_, &BackgroundController::frameChanged, this, [this] { update(); });
        connect(controller_, &BackgroundController::changed, this, [this] { update(); });
    }
    ReportSize();
    update();
    emit controllerChanged();
}

void BackdropItem::setRadius(qreal radius) {
    if (qFuzzyCompare(radius_, radius)) return;
    radius_ = radius;
    update();
    emit radiusChanged();
}

void BackdropItem::paint(QPainter* painter) {
    if (controller_ == nullptr || controller_->frame().isNull()) return;
    const QImage& frame = controller_->frame();
    QRectF area = boundingRect();
    if (controller_->fits()) {
        QSizeF size = QSizeF(frame.size()).scaled(area.size(), Qt::KeepAspectRatio);
        area = QRectF(area.center() - QPointF(size.width() / 2, size.height() / 2), size);
    }
    if (radius_ > 0) {
        QPainterPath shape;
        shape.addRoundedRect(boundingRect(), radius_, radius_);
        painter->setClipPath(shape);
    }
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawImage(area, frame);
}

void BackdropItem::geometryChange(const QRectF& now, const QRectF& before) {
    QQuickPaintedItem::geometryChange(now, before);
    if (now.size() != before.size()) ReportSize();
}

void BackdropItem::itemChange(ItemChange change, const ItemChangeData& data) {
    QQuickPaintedItem::itemChange(change, data);
    if (change == ItemDevicePixelRatioHasChanged || change == ItemSceneChange) ReportSize();
}

void BackdropItem::ReportSize() {
    if (controller_ == nullptr || window() == nullptr) return;
    const qreal ratio = window()->effectiveDevicePixelRatio();
    controller_->setSize(
        QSize(static_cast<int>(std::lround(width() * ratio)), static_cast<int>(std::lround(height() * ratio))));
}

}
