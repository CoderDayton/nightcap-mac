// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/background_controller.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QPointer>
#include <QThreadPool>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "bridge/config_controller.h"

namespace nightcap::ui {
namespace {

constexpr qint64 kMaximumFileBytes = 64LL * 1024 * 1024;
constexpr int kMaximumStillSide = 16384;
// Each frame of an animation is decoded while it plays, so its frames are held to a smaller size.
constexpr int kMaximumFrameSide = 4096;
constexpr int kShortestFrameMs = 1000 / 30;
// Frames slower than this to prepare, this many in a row, stop the animation.
constexpr qint64 kFrameBudgetMs = 25;
constexpr int kSlowFramesAllowed = 15;
constexpr int kSettleMs = 120;

constexpr const char* kKeys[] = {"launcher.background",      "launcher.background_file", "launcher.background_fit",
                                 "launcher.background_blur", "launcher.glass",           "launcher.glass_frost"};
// Full frost blurs this many pixels beyond the picture's own blur.
constexpr int kMostFrost = 48;

// One pass of a box blur along a line of `count` pixels `stride` apart, edges extended.
void BlurLine(QRgb* line, int count, int stride, int radius, std::vector<QRgb>& scratch) {
    scratch.resize(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index) scratch[static_cast<std::size_t>(index)] = line[index * stride];
    const auto at = [&](int index) { return scratch[static_cast<std::size_t>(std::clamp(index, 0, count - 1))]; };
    std::array<int, 4> sum{};
    const auto add = [&sum](QRgb pixel, int sign) {
        sum[0] += sign * qAlpha(pixel);
        sum[1] += sign * qRed(pixel);
        sum[2] += sign * qGreen(pixel);
        sum[3] += sign * qBlue(pixel);
    };
    for (int offset = -radius; offset <= radius; ++offset) add(at(offset), 1);
    const int width = 2 * radius + 1;
    for (int index = 0; index < count; ++index) {
        line[index * stride] = qRgba(sum[1] / width, sum[2] / width, sum[3] / width, sum[0] / width);
        add(at(index - radius), -1);
        add(at(index + radius + 1), 1);
    }
}

// Three box passes each way come close to a gaussian blur.
void Blur(QImage& image, int radius) {
    std::vector<QRgb> scratch;
    auto* pixels = reinterpret_cast<QRgb*>(image.bits());
    const int stride = static_cast<int>(image.bytesPerLine() / 4);
    for (int pass = 0; pass < 3; ++pass) {
        for (int y = 0; y < image.height(); ++y) BlurLine(pixels + y * stride, image.width(), 1, radius, scratch);
        for (int x = 0; x < image.width(); ++x) BlurLine(pixels + x, image.height(), stride, radius, scratch);
    }
}

QString Named(const QString& file) { return QFileInfo(file).fileName(); }

void Grade(QImage& image, double saturation, double brightness) {
    const auto apply = [&](int channel, int grey) {
        return std::clamp(static_cast<int>(std::lround((grey + saturation * (channel - grey)) * brightness)), 0, 255);
    };
    for (int y = 0; y < image.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = line[x];
            const int grey = qGray(pixel);
            const int alpha = qAlpha(pixel);
            // Premultiplied: no channel may pass the alpha.
            line[x] = qRgba(std::min(apply(qRed(pixel), grey), alpha), std::min(apply(qGreen(pixel), grey), alpha),
                            std::min(apply(qBlue(pixel), grey), alpha), alpha);
        }
    }
}

}

QRectF DrawnArea(QSizeF frame, QSizeF target, bool fits) {
    if (!fits || frame.isEmpty()) return {QPointF(), target};
    const QSizeF size = frame.scaled(target, Qt::KeepAspectRatio);
    return {QPointF((target.width() - size.width()) / 2, (target.height() - size.height()) / 2), size};
}

QImage PrepareFrost(const QImage& source, QSize target, config::BackgroundFit fit, int blur, int frost,
                    config::LauncherGlass look, QColor tint) {
    if (source.isNull() || target.isEmpty()) return {};
    // A quarter-size copy carries the blur; even with no frost it is soft enough once spread to the window's size.
    const int soft = std::max(1, blur + (frost * kMostFrost + 50) / 100);
    QImage small = PrepareBackground(source, target, fit, soft, true);
    if (look == config::LauncherGlass::kSmoked) {
        Grade(small, 0.35, 0.7);
    } else {
        Grade(small, 1.25, 1.0);
    }
    QImage out(target, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF area = DrawnArea(small.size(), QSizeF(target), fit == config::BackgroundFit::kFit);
    painter.drawImage(area, small);
    painter.fillRect(area, tint);
    return out;
}

QImage PrepareBackground(const QImage& source, QSize target, config::BackgroundFit fit, int blur, bool every_frame) {
    if (source.isNull() || target.isEmpty()) return {};
    QImage picture = source;
    if (fit == config::BackgroundFit::kFill) {
        const QSize crop = target.scaled(source.size(), Qt::KeepAspectRatio);
        picture = source.copy(
            QRect(QPoint((source.width() - crop.width()) / 2, (source.height() - crop.height()) / 2), crop));
    }
    QSize size = picture.size();
    if (size.width() > target.width() || size.height() > target.height()) {
        size = size.scaled(target, Qt::KeepAspectRatio);
    }
    // A smaller copy loses no more detail than the blur hides: half for a light blur, a quarter for a strong one.
    const int shrink = blur <= 0 ? 1 : blur < 8 && !every_frame ? 2 : 4;
    if (shrink > 1) size = QSize(std::max(1, size.width() / shrink), std::max(1, size.height() / shrink));
    QImage out = picture.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                     .convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (blur > 0) {
        // `blur` is about the softness in pixels of the area drawn into; the copy needs it in its own pixels.
        const int drawn = fit == config::BackgroundFit::kFill
                              ? target.width()
                              : picture.size().scaled(target, Qt::KeepAspectRatio).width();
        const double spread = static_cast<double>(blur) * size.width() / std::max(1, drawn);
        // Three box passes of radius r soften like a gaussian of sigma sqrt(r(r+1)). Below one, the smaller
        // copy alone is soft enough.
        const auto radius = static_cast<int>(std::lround((std::sqrt(1 + 4 * spread * spread) - 1) / 2));
        if (radius > 0) Blur(out, radius);
    }
    return out;
}

BackgroundController::BackgroundController(ConfigController* config, QObject* parent)
    : QObject(parent), config_(config) {
    settle_.setSingleShot(true);
    settle_.setInterval(kSettleMs);
    step_.setSingleShot(true);
    connect(&settle_, &QTimer::timeout, this, &BackgroundController::Load);
    connect(&step_, &QTimer::timeout, this, &BackgroundController::Step);
    for (const char* key : kKeys) {
        if (SettingItem* item = config_->item(QString::fromLatin1(key)); item != nullptr) {
            connect(item, &SettingItem::valueChanged, &settle_, qOverload<>(&QTimer::start));
        }
    }
}

BackgroundController::~BackgroundController() = default;

void BackgroundController::setPlaying(bool playing) {
    if (playing_ == playing) return;
    playing_ = playing;
    emit playingChanged();
    if (playing_) {
        Schedule();
    } else {
        step_.stop();
    }
}

void BackgroundController::setSize(QSize device_pixels) {
    if (device_pixels.isEmpty() || size_ == device_pixels) return;
    size_ = device_pixels;
    // A still picture is read for the size it is drawn at, so a new size reads it again.
    if (reader_ == nullptr) reread_ = true;
    settle_.start();
}

void BackgroundController::setFrostTint(const QColor& tint) {
    if (frost_tint_ == tint) return;
    frost_tint_ = tint;
    emit frostTintChanged();
    // Through the settle timer, so dragging the tint frosts once it rests.
    settle_.start();
}

void BackgroundController::Load() {
    const auto text = [this](const char* key) {
        SettingItem* item = config_->item(QString::fromLatin1(key));
        return item == nullptr ? QString() : item->value().toString();
    };
    const auto number = [this](const char* key) {
        SettingItem* item = config_->item(QString::fromLatin1(key));
        return item == nullptr ? 0 : static_cast<int>(item->number());
    };
    const QString file =
        text("launcher.background") == QLatin1String("picture") ? text("launcher.background_file") : QString();
    const config::BackgroundFit fit = text("launcher.background_fit") == QLatin1String("fit")
                                          ? config::BackgroundFit::kFit
                                          : config::BackgroundFit::kFill;
    const bool refit = fit != fit_;
    fit_ = fit;
    const int blur = number("launcher.background_blur");
    // A still picture whose fit and blur stay needs only its frost again; an animation's frame may be for an old size.
    const bool reblur = refit || blur != blur_ || reader_ != nullptr;
    blur_ = blur;
    const QString glass = text("launcher.glass");
    glass_ = glass == QLatin1String("frosted")  ? config::LauncherGlass::kFrosted
             : glass == QLatin1String("smoked") ? config::LauncherGlass::kSmoked
                                                : config::LauncherGlass::kOff;
    frost_amount_ = number("launcher.glass_frost");
    if (refit) emit changed();
    if (file == file_ && !reread_) {
        if (reblur) {
            Prepare();
        } else {
            Frost();
        }
        return;
    }
    file_ = file;
    reread_ = false;
    ++generation_;
    step_.stop();
    const bool was_animated = reader_ != nullptr;
    reader_.reset();
    if (was_animated) emit changed();
    source_ = QImage();
    slow_ = 0;
    frames_ = 0;
    if (file_.isEmpty()) {
        frame_ = QImage();
        problem_.clear();
        Frost();
        emit frameChanged();
        emit changed();
        return;
    }
    if (size_.isEmpty()) return;
    const QFileInfo info(file_);
    if (!info.isFile()) return Fail(tr("%1 isn't there anymore. Pick the picture again.").arg(Named(file_)));
    if (info.size() > kMaximumFileBytes) return Fail(tr("%1 is over 64 MB.").arg(Named(file_)));
    QImageReader probe(file_);
    const QSize size = probe.size();
    if (!probe.canRead() || !size.isValid()) {
        return Fail(tr("%1 isn't a picture the launcher can show. Use PNG, JPEG, WebP or GIF.").arg(Named(file_)));
    }
    if (probe.supportsAnimation() && probe.imageCount() != 1) {
        if (std::max(size.width(), size.height()) > kMaximumFrameSide) {
            return Fail(tr("%1's frames are over 4096 pixels across.").arg(Named(file_)));
        }
        reader_ = std::make_unique<QImageReader>(file_);
        if (!ReadNext()) return Fail(tr("%1 couldn't be read.").arg(Named(file_)));
        Prepare();
        emit changed();
        Schedule();
        return;
    }
    if (std::max(size.width(), size.height()) > kMaximumStillSide) {
        return Fail(tr("%1 is over 16384 pixels across.").arg(Named(file_)));
    }
    // Decoding a large picture takes long enough to stall the window, so it is read on a worker.
    const QPointer<BackgroundController> guard(this);
    const int generation = generation_;
    // The reader scales before it turns the picture upright, so a quarter-turned one is sized on its side.
    const bool turned = probe.transformation().testFlag(QImageIOHandler::TransformationRotate90);
    QSize cover = (turned ? size.transposed() : size).scaled(size_, Qt::KeepAspectRatioByExpanding);
    if (turned) cover.transpose();
    QThreadPool::globalInstance()->start([guard, generation, file = file_, size, cover] {
        QImageReader reader(file);
        reader.setAutoTransform(true);
        if (cover.width() < size.width()) reader.setScaledSize(cover);
        const QImage read = reader.read();
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [guard, generation, read] {
                if (guard == nullptr || guard->generation_ != generation) return;
                if (read.isNull()) {
                    guard->Fail(tr("%1 couldn't be read.").arg(Named(guard->file_)));
                    return;
                }
                guard->source_ = read;
                guard->Prepare();
            },
            Qt::QueuedConnection);
    });
}

void BackgroundController::Prepare() {
    if (source_.isNull()) return;
    Show(PrepareBackground(source_, size_, fit_, blur_, animated()));
    Frost();
}

void BackgroundController::Frost() {
    // An animation's every frame would need its own frost, so its glass is tinted instead.
    const bool wanted = glass_ != config::LauncherGlass::kOff && reader_ == nullptr && !source_.isNull();
    if (!wanted && frost_.isNull()) return;
    frost_ = wanted ? PrepareFrost(source_, size_, fit_, blur_, frost_amount_, glass_, frost_tint_) : QImage();
    emit frostChanged();
}

void BackgroundController::Show(QImage frame) {
    // An animation stopped for drawing too slowly keeps saying so while its held frame is prepared again.
    const bool stalled = slow_ >= kSlowFramesAllowed;
    const bool appeared = frame_.isNull() || (!problem_.isEmpty() && !stalled);
    frame_ = std::move(frame);
    ++frames_;
    if (!stalled) problem_.clear();
    emit frameChanged();
    if (appeared) emit changed();
}

void BackgroundController::Fail(const QString& problem) {
    step_.stop();
    reader_.reset();
    source_ = QImage();
    frame_ = QImage();
    Frost();
    problem_ = problem;
    // The next change tries again: the file may be back.
    reread_ = true;
    emit frameChanged();
    emit changed();
}

bool BackgroundController::ReadNext() {
    QImage next;
    if (!reader_->read(&next)) {
        // Past the last frame: start over, as browsers loop a GIF.
        reader_ = std::make_unique<QImageReader>(file_);
        if (!reader_->read(&next)) return false;
    }
    source_ = std::move(next);
    delay_ = reader_->nextImageDelay();
    return true;
}

void BackgroundController::Step() {
    drawing_.start();
    if (!ReadNext()) return Fail(tr("%1 stopped partway through.").arg(Named(file_)));
    Prepare();
    slow_ = drawing_.elapsed() > kFrameBudgetMs ? slow_ + 1 : 0;
    if (slow_ >= kSlowFramesAllowed) {
        problem_ = tr("The animation was too slow to draw on this computer, so it holds one frame.");
        emit changed();
        return;
    }
    Schedule();
}

void BackgroundController::Schedule() {
    if (!playing_ || reader_ == nullptr || slow_ >= kSlowFramesAllowed) return;
    // Browsers show frames of 10 ms or less at 100 ms; GIFs made for them expect it.
    const int delay = delay_ <= 10 ? 100 : delay_;
    step_.start(std::max(delay, kShortestFrameMs));
}

}
