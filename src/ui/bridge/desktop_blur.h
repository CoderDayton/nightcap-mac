// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QPointer>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>

namespace nightcap::ui {

class SurfaceEffect;

// Asks the compositor to blur the desktop behind `target`, in its rounded shape. The standard request
// (ext-background-effect-v1) reaches KWin 6.7+, GNOME 51+, Hyprland, niri and COSMIC; older KWin gets its own, through
// KWindowSystem. Elsewhere this does nothing and `Available()` says so.
class DesktopBlur : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QWindow* target READ target WRITE setTarget NOTIFY changed)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(qreal radius READ radius WRITE setRadius NOTIFY changed)

public:
    enum class Via { kNone, kStandard, kKde };

    explicit DesktopBlur(QObject* parent = nullptr);
    ~DesktopBlur() override;

    static Via Route();
    static bool Available() { return Route() != Via::kNone; }
    // The compositor says whether it blurs a moment after the launcher connects, and again when that changes.
    static void OnAvailabilityChange(QObject* context, const std::function<void()>& changed);

    QWindow* target() const { return window_; }
    void setTarget(QWindow* window);
    bool enabled() const { return enabled_; }
    void setEnabled(bool enabled);
    qreal radius() const { return radius_; }
    void setRadius(qreal radius);
    // Whether the compositor has been asked to blur, for tests.
    bool applied() const { return applied_; }

signals:
    void changed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void Apply();
    void Withdraw();
    void ApplyStandard(const QRegion& shape);
    // Drops the standard request without a commit, for a surface that is gone or going.
    void Forget();

    QPointer<QWindow> window_;
    std::unique_ptr<SurfaceEffect> effect_;
    QMetaObject::Connection surface_gone_;
    bool enabled_ = false;
    bool applied_ = false;
    // Which request `applied_` stands for.
    Via via_ = Via::kNone;
    qreal radius_ = 0;
};

}
