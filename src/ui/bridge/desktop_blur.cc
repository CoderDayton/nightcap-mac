// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/desktop_blur.h"

#include <QPainterPath>
#include <QRegion>

#if NIGHTCAP_UI_HAS_KWINDOWSYSTEM
#include <KWindowEffects>
#endif

namespace nightcap::ui {

DesktopBlur::DesktopBlur(QObject* parent) : QObject(parent) {}

bool DesktopBlur::Available() {
#if NIGHTCAP_UI_HAS_KWINDOWSYSTEM
    return KWindowEffects::isEffectAvailable(KWindowEffects::BlurBehind);
#else
    return false;
#endif
}

void DesktopBlur::setTarget(QWindow* window) {
    if (window_ == window) return;
    if (window_ != nullptr) {
        disconnect(window_, nullptr, this, nullptr);
#if NIGHTCAP_UI_HAS_KWINDOWSYSTEM
        if (applied_) KWindowEffects::enableBlurBehind(window_, false);
#endif
    }
    window_ = window;
    applied_ = false;
    if (window_ != nullptr) {
        connect(window_, &QWindow::widthChanged, this, &DesktopBlur::Apply);
        connect(window_, &QWindow::heightChanged, this, &DesktopBlur::Apply);
        connect(window_, &QWindow::visibleChanged, this, &DesktopBlur::Apply);
    }
    Apply();
    emit changed();
}

void DesktopBlur::setEnabled(bool enabled) {
    if (enabled_ == enabled) return;
    enabled_ = enabled;
    Apply();
    emit changed();
}

void DesktopBlur::setRadius(qreal radius) {
    if (qFuzzyCompare(radius_, radius)) return;
    radius_ = radius;
    Apply();
    emit changed();
}

void DesktopBlur::Apply() {
#if NIGHTCAP_UI_HAS_KWINDOWSYSTEM
    if (window_ == nullptr || !window_->isVisible()) return;
    if (!enabled_) {
        if (applied_) KWindowEffects::enableBlurBehind(window_, false);
        applied_ = false;
        return;
    }
    // Square corners would blur past the window's rounded ones.
    QPainterPath shape;
    shape.addRoundedRect(QRectF(QPointF(), window_->size()), radius_, radius_);
    KWindowEffects::enableBlurBehind(window_, true, QRegion(shape.toFillPolygon().toPolygon()));
    applied_ = true;
#endif
}

}
