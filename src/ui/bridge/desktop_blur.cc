// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/desktop_blur.h"

#include <QGuiApplication>
#include <QPainterPath>
#include <QPlatformSurfaceEvent>
#include <QQuickWindow>
#include <QRegion>

#if NIGHTCAP_UI_HAS_KWINDOWSYSTEM
#include <KWindowEffects>
#endif

#if NIGHTCAP_UI_HAS_BACKGROUND_EFFECT
#include <QtWaylandClient/QWaylandClientExtensionTemplate>
#include <QtWaylandClient/private/qwaylandwindow_p.h>
#include <wayland-client.h>

#include "qwayland-ext-background-effect-v1.h"
#endif

namespace nightcap::ui {

#if NIGHTCAP_UI_HAS_BACKGROUND_EFFECT

// One window's request to the compositor; dropping it withdraws the blur at the window's next commit.
class SurfaceEffect : public QtWayland::ext_background_effect_surface_v1 {
public:
    using ext_background_effect_surface_v1::ext_background_effect_surface_v1;
    ~SurfaceEffect() override { destroy(); }
};

namespace {

// Sends the surface's pending blur change. On the GPU a render thread attaches and commits frames, so a commit from
// here could land between its attach and commit; a new frame carries the change instead.
void CommitSoon(QWindow* window, QtWaylandClient::QWaylandWindow* wayland) {
    auto* quick = qobject_cast<QQuickWindow*>(window);
    if (quick != nullptr && quick->rendererInterface()->graphicsApi() != QSGRendererInterface::Software) {
        quick->update();
        return;
    }
    wayland->commit();
}

class EffectManager
    : public QWaylandClientExtensionTemplate<EffectManager, &QtWayland::ext_background_effect_manager_v1::destroy>,
      public QtWayland::ext_background_effect_manager_v1 {
    Q_OBJECT

public:
    EffectManager() : QWaylandClientExtensionTemplate(1) {
        connect(this, &QWaylandClientExtension::activeChanged, this, &EffectManager::blurChanged);
        initialize();
    }

    bool Blurs() const { return isActive() && blur_; }

signals:
    void blurChanged();

protected:
    void ext_background_effect_manager_v1_capabilities(uint32_t flags) override {
        const bool blur = (flags & capability_blur) != 0;
        if (blur == blur_) return;
        blur_ = blur;
        emit blurChanged();
    }

private:
    bool blur_ = false;
};

// Bound once for the whole launcher, on Wayland only. It lives as long as the connection does.
EffectManager* Manager() {
    if (QGuiApplication::platformName() != QLatin1String("wayland")) return nullptr;
    static auto* const manager = new EffectManager();
    return manager;
}

}

#else

class SurfaceEffect {};

#endif

namespace {

QRegion Shape(QSize size, qreal radius) {
    // Square corners would blur past the window's rounded ones.
    QPainterPath shape;
    shape.addRoundedRect(QRectF(QPointF(), size), radius, radius);
    return QRegion(shape.toFillPolygon().toPolygon());
}

bool KdeBlurs() {
#if NIGHTCAP_UI_HAS_KWINDOWSYSTEM
    return KWindowEffects::isEffectAvailable(KWindowEffects::BlurBehind);
#else
    return false;
#endif
}

}

DesktopBlur::DesktopBlur(QObject* parent) : QObject(parent) {
    OnAvailabilityChange(this, [this] { Apply(); });
}

DesktopBlur::~DesktopBlur() = default;

DesktopBlur::Via DesktopBlur::Route() {
#if NIGHTCAP_UI_HAS_BACKGROUND_EFFECT
    if (EffectManager* manager = Manager(); manager != nullptr && manager->Blurs()) return Via::kStandard;
#endif
    return KdeBlurs() ? Via::kKde : Via::kNone;
}

void DesktopBlur::OnAvailabilityChange(QObject* context, const std::function<void()>& changed) {
#if NIGHTCAP_UI_HAS_BACKGROUND_EFFECT
    if (EffectManager* manager = Manager(); manager != nullptr) {
        connect(manager, &EffectManager::blurChanged, context, changed);
    }
#else
    Q_UNUSED(context);
    Q_UNUSED(changed);
#endif
}

void DesktopBlur::setTarget(QWindow* window) {
    if (window_ == window) return;
    if (window_ != nullptr) {
        disconnect(window_, nullptr, this, nullptr);
        window_->removeEventFilter(this);
        Withdraw();
    }
    window_ = window;
    if (window_ != nullptr) {
        connect(window_, &QWindow::widthChanged, this, &DesktopBlur::Apply);
        connect(window_, &QWindow::heightChanged, this, &DesktopBlur::Apply);
        window_->installEventFilter(this);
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

bool DesktopBlur::eventFilter(QObject* watched, QEvent* event) {
    if (watched != window_) return QObject::eventFilter(watched, event);
    if (event->type() == QEvent::PlatformSurface && static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() ==
                                                        QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
        // The request belongs to the surface going away; the next one is asked again once it shows.
        Forget();
    } else if (event->type() == QEvent::Expose && enabled_ && !applied_ && window_->isExposed()) {
        Apply();
    }
    return QObject::eventFilter(watched, event);
}

void DesktopBlur::Apply() {
    if (window_ == nullptr || !window_->isVisible()) return;
    if (!enabled_) return Withdraw();
    const QRegion shape = Shape(window_->size(), radius_);
    const Via route = Route();
    // The compositor can start or stop offering the standard request; only one request may stand at a time.
    if (applied_ && route != via_) Withdraw();
    switch (route) {
    case Via::kStandard: ApplyStandard(shape); break;
    case Via::kKde:
#if NIGHTCAP_UI_HAS_KWINDOWSYSTEM
        KWindowEffects::enableBlurBehind(window_, true, shape);
        applied_ = true;
        via_ = Via::kKde;
#endif
        break;
    case Via::kNone: break;
    }
}

void DesktopBlur::Withdraw() {
    if (!applied_) return;
    applied_ = false;
#if NIGHTCAP_UI_HAS_BACKGROUND_EFFECT
    if (effect_ != nullptr) {
        Forget();
        auto* wayland =
            window_ == nullptr ? nullptr : dynamic_cast<QtWaylandClient::QWaylandWindow*>(window_->handle());
        if (wayland != nullptr && window_->isExposed()) CommitSoon(window_, wayland);
        return;
    }
#endif
#if NIGHTCAP_UI_HAS_KWINDOWSYSTEM
    if (window_ != nullptr) KWindowEffects::enableBlurBehind(window_, false);
#endif
}

void DesktopBlur::ApplyStandard(const QRegion& shape) {
#if NIGHTCAP_UI_HAS_BACKGROUND_EFFECT
    auto* wayland = dynamic_cast<QtWaylandClient::QWaylandWindow*>(window_->handle());
    if (wayland == nullptr) return;
    ::wl_surface* surface = wayland->wlSurface();
    auto* app = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (surface == nullptr || app == nullptr) return;
    if (effect_ == nullptr) {
        effect_ = std::make_unique<SurfaceEffect>(Manager()->get_background_effect(surface));
        // Hiding can take the wl_surface away with no platform surface event; the request goes with it.
        surface_gone_ =
            connect(wayland, &QtWaylandClient::QWaylandWindow::wlSurfaceDestroyed, this, &DesktopBlur::Forget);
    }
    ::wl_region* region = wl_compositor_create_region(app->compositor());
    for (const QRect& rect : shape) wl_region_add(region, rect.x(), rect.y(), rect.width(), rect.height());
    effect_->set_blur_region(region);
    wl_region_destroy(region);
    // The region takes effect at the surface's next commit; a window not yet shown commits it with its first frame.
    if (window_->isExposed()) CommitSoon(window_, wayland);
    applied_ = true;
    via_ = Via::kStandard;
#else
    Q_UNUSED(shape);
#endif
}

void DesktopBlur::Forget() {
    disconnect(surface_gone_);
    effect_.reset();
    applied_ = false;
}

}

#if NIGHTCAP_UI_HAS_BACKGROUND_EFFECT
#include "desktop_blur.moc"
#endif
