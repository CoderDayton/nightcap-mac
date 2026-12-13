// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/glass_item.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QQuickWindow>
#include <QSGRectangleNode>
#include <QSGRenderNode>
#include <QSGRendererInterface>

#include <algorithm>

namespace nightcap::ui {
namespace {

// The light along the top fades out over this many pixels.
constexpr qreal kSheenDepth = 48;

QColor White(qreal alpha) { return QColor::fromRgbF(1, 1, 1, static_cast<float>(std::clamp(alpha, 0.0, 1.0))); }

class GlassNode : public QSGRenderNode {
public:
    explicit GlassNode(QQuickWindow* window) : window_(window) {}

    void render(const RenderState* state) override {
        auto* painter = static_cast<QPainter*>(
            window_->rendererInterface()->getResource(window_, QSGRendererInterface::PainterResource));
        if (painter == nullptr) return;
        // The software renderer still calls a node clipped out of sight, with an empty region and no clip of its own.
        const QRegion* clip = state->clipRegion();
        if (clip != nullptr && clip->isEmpty()) return;
        painter->save();
        // Before the transform: the region is already in the window's coordinates.
        if (clip != nullptr) painter->setClipRegion(*clip, Qt::ReplaceClip);
        const QTransform transform = matrix()->toTransform();
        painter->setTransform(transform);
        painter->setOpacity(inheritedOpacity());
        layer.frost = frost.isNull() ? nullptr : &frost;
        layer.at = transform.map(QPointF());
        PaintGlass(*painter, size, layer);
        painter->restore();
    }
    // Without it the software renderer redraws the whole window for every change.
    RenderingFlags flags() const override { return BoundedRectRendering; }
    QRectF rect() const override { return {QPointF(), size}; }

    QImage frost;
    QSizeF size;
    GlassLayer layer;

private:
    QQuickWindow* window_;
};

}

void PaintGlass(QPainter& painter, QSizeF size, const GlassLayer& layer) {
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    const QRectF area(QPointF(), size);
    QPainterPath shape;
    shape.addRoundedRect(area, layer.radius, layer.radius);
    if (layer.frost != nullptr && !layer.frost->isNull()) {
        QBrush patch(*layer.frost);
        // From the frost's device pixels to the card's own logical ones. With the painter's own scale this is a pure
        // move, so the patch is copied, not resampled.
        patch.setTransform(QTransform::fromScale(1 / layer.ratio, 1 / layer.ratio) *
                           QTransform::fromTranslate(-layer.at.x(), -layer.at.y()));
        painter.fillPath(shape, patch);
    }
    if (layer.tint.alpha() > 0) painter.fillPath(shape, layer.tint);
    if (layer.edge <= 0) return;
    const qreal depth = std::min(area.height(), kSheenDepth);
    QLinearGradient sheen(area.topLeft(), QPointF(0, depth));
    sheen.setColorAt(0, White(0.14 * layer.edge));
    sheen.setColorAt(1, White(0));
    painter.save();
    painter.setClipRect(QRectF(0, 0, size.width(), depth), Qt::IntersectClip);
    painter.fillPath(shape, sheen);
    painter.restore();
    QLinearGradient rim(area.topLeft(), area.bottomLeft());
    rim.setColorAt(0, White(0.6 * layer.edge));
    rim.setColorAt(1, White(0.12 * layer.edge));
    painter.setPen(QPen(QBrush(rim), 1));
    painter.setBrush(Qt::NoBrush);
    const qreal inset = std::max(0.0, layer.radius - 0.5);
    painter.drawRoundedRect(area.adjusted(0.5, 0.5, -0.5, -0.5), inset, inset);
}

GlassItem::GlassItem(QQuickItem* parent) : QQuickItem(parent) { setFlag(ItemHasContents); }

void GlassItem::setController(BackgroundController* controller) {
    if (controller_ == controller) return;
    if (controller_ != nullptr) disconnect(controller_, nullptr, this, nullptr);
    controller_ = controller;
    if (controller_ != nullptr) connect(controller_, &BackgroundController::frostChanged, this, &QQuickItem::update);
    update();
    emit controllerChanged();
}

void GlassItem::setRadius(qreal radius) {
    if (qFuzzyCompare(radius_, radius)) return;
    radius_ = radius;
    update();
    emit lookChanged();
}

void GlassItem::setTint(const QColor& tint) {
    if (tint_ == tint) return;
    tint_ = tint;
    update();
    emit lookChanged();
}

void GlassItem::setEdge(qreal edge) {
    if (qFuzzyCompare(edge_, edge)) return;
    edge_ = edge;
    update();
    emit lookChanged();
}

QSGNode* GlassItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    if (width() <= 0 || height() <= 0) {
        delete old;
        return nullptr;
    }
    if (window()->rendererInterface()->graphicsApi() != QSGRendererInterface::Software) {
        auto* plain = static_cast<QSGRectangleNode*>(old);
        if (plain == nullptr) plain = window()->createRectangleNode();
        plain->setRect(boundingRect());
        plain->setColor(tint_);
        return plain;
    }
    auto* node = static_cast<GlassNode*>(old);
    if (node == nullptr) node = new GlassNode(window());
    // A shared copy: the controller's image is not copied unless it changes.
    node->frost = controller_ != nullptr && controller_->frosted() ? controller_->frost() : QImage();
    node->size = size();
    node->layer.ratio = window()->effectiveDevicePixelRatio();
    node->layer.radius = radius_;
    node->layer.tint = tint_;
    node->layer.edge = edge_;
    node->markDirty(QSGNode::DirtyMaterial);
    return node;
}

void GlassItem::geometryChange(const QRectF& now, const QRectF& before) {
    QQuickItem::geometryChange(now, before);
    if (now.size() != before.size()) update();
}

}
