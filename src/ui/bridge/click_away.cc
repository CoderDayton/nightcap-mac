// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/click_away.h"

#include <QMouseEvent>
#include <QQuickItem>

namespace nightcap::ui {

ClickAway::ClickAway(QObject* parent) : QObject(parent) {}

void ClickAway::setTarget(QQuickWindow* window) {
    if (window_ == window) return;
    if (window_ != nullptr) window_->removeEventFilter(this);
    window_ = window;
    if (window_ != nullptr) window_->installEventFilter(this);
    emit targetChanged();
}

bool ClickAway::eventFilter(QObject* watched, QEvent* event) {
    if (watched != window_ || event->type() != QEvent::MouseButtonPress) return false;
    QQuickItem* held = window_->activeFocusItem();
    if (held == nullptr || !(held->inherits("QQuickTextInput") || held->inherits("QQuickTextEdit"))) return false;
    const QPointF at = held->mapFromScene(static_cast<QMouseEvent*>(event)->scenePosition());
    if (!held->contains(at)) held->setFocus(false);
    return false;
}

}
