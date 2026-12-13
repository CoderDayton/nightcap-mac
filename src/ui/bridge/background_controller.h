// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QSize>
#include <QString>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <memory>

#include "nightcap/config/settings.h"

class QImageReader;

namespace nightcap::ui {

class ConfigController;

// The picture behind the launcher, scaled and blurred for the size it is drawn at. Blur keeps half of `target` per
// side below 8 pixels and a quarter from 8, which the renderer scales up; nothing is ever scaled up here.
// `every_frame`, for an animation's frames, keeps the quarter at any blur, so no frame costs more than a strong
// blur's. Dim is not applied: the window lays its own background over the picture at that strength.
QImage PrepareBackground(const QImage& source, QSize target, config::BackgroundFit fit, int blur,
                         bool every_frame = false);

// Where a frame prepared for `target` lies in it: all of it under Fill, centred at the frame's shape under Fit.
QRectF DrawnArea(QSizeF frame, QSizeF target, bool fits);

// What the window's glass shows: the picture laid out as the window draws it, blurred `frost` percent of 48 pixels
// beyond `blur`, more colorful for Frosted and grey and darker for Smoked, with `tint` laid over it. It is `target`'s
// full size, so the glass copies its patch without scaling it; under Fit it is clear around the picture.
QImage PrepareFrost(const QImage& source, QSize target, config::BackgroundFit fit, int blur, int frost,
                    config::LauncherGlass look, QColor tint = Qt::transparent);

// Reads launcher.background*: a still picture is read on a worker thread and prepared once per size or setting; an
// animation steps on a timer, at most 30 frames a second and only while `playing`. Stopped, it holds its frame and
// costs nothing.
class BackgroundController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by Backend")
    Q_PROPERTY(bool shown READ shown NOTIFY changed)
    Q_PROPERTY(bool animated READ animated NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)
    Q_PROPERTY(bool fits READ fits NOTIFY changed)
    Q_PROPERTY(bool playing READ playing WRITE setPlaying NOTIFY playingChanged)
    Q_PROPERTY(bool frosted READ frosted NOTIFY frostChanged)
    // The glass's tint, baked into the frost so the window draws it in the same layer.
    Q_PROPERTY(QColor frostTint READ frostTint WRITE setFrostTint NOTIFY frostTintChanged)

public:
    explicit BackgroundController(ConfigController* config, QObject* parent = nullptr);
    ~BackgroundController() override;

    bool shown() const { return !frame_.isNull(); }
    bool animated() const { return reader_ != nullptr; }
    QString problem() const { return problem_; }
    bool fits() const { return fit_ == config::BackgroundFit::kFit; }
    bool playing() const { return playing_; }
    const QImage& frame() const { return frame_; }
    // The frosted copy while glass is on over a still picture; empty otherwise.
    bool frosted() const { return !frost_.isNull(); }
    const QImage& frost() const { return frost_; }
    QColor frostTint() const { return frost_tint_; }
    // Frames shown since the picture was chosen.
    int frames() const { return frames_; }

    void setPlaying(bool playing);
    void setSize(QSize device_pixels);
    void setFrostTint(const QColor& tint);

signals:
    void changed();
    void frameChanged();
    void playingChanged();
    void frostChanged();
    void frostTintChanged();

private:
    void Load();
    void Show(QImage frame);
    void Fail(const QString& problem);
    void Prepare();
    void Frost();
    void Step();
    void Schedule();
    bool ReadNext();

    ConfigController* config_;
    QTimer settle_;
    QTimer step_;
    QElapsedTimer drawing_;
    QString file_;
    config::BackgroundFit fit_ = config::BackgroundFit::kFill;
    int blur_ = 0;
    config::LauncherGlass glass_ = config::LauncherGlass::kOff;
    int frost_amount_ = 0;
    QColor frost_tint_ = Qt::transparent;
    QSize size_;
    bool playing_ = false;
    bool reread_ = false;
    // The still picture as read, or the animation's current frame, before it is prepared.
    QImage source_;
    QImage frame_;
    QImage frost_;
    QString problem_;
    std::unique_ptr<QImageReader> reader_;
    int delay_ = 0;
    int frames_ = 0;
    int slow_ = 0;
    // Bumped by each Load, so a worker's late result for an older picture is dropped.
    int generation_ = 0;
};

}
