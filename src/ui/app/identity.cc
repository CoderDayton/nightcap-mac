// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/identity.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStyleHints>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#if NIGHTCAP_UI_GPU_PROBE
#include <QOffscreenSurface>
#include <rhi/qrhi.h>
#endif

#include "nightcap/platform/application.h"
#include "nightcap/runtime/build_info.h"

namespace nightcap::ui {
namespace {

// A theme lookup for "...nightcap-mac" falls back to "...nightcap", the
// Android edition's icon, when no theme holds ours under its exact name. The
// default icon sits under the install prefix, outside every theme.
bool ThemeHoldsIcon(const QString& id) {
    for (const QString& root : QIcon::themeSearchPaths()) {
        const QDir hicolor(root + QStringLiteral("/hicolor"));
        for (const QString& size : hicolor.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const QString apps = hicolor.filePath(size + QStringLiteral("/apps/") + id);
            if (QFileInfo::exists(apps + QStringLiteral(".svg")) || QFileInfo::exists(apps + QStringLiteral(".png"))) {
                return true;
            }
        }
    }
    return false;
}

bool IsDark(const QPalette& palette) { return palette.color(QPalette::Window).lightness() < 128; }

constexpr QColor kLightInk(0xfc, 0xfc, 0xfc);
constexpr QColor kDarkInk(0x1f, 0x1f, 0x23);

void SetAccent(QPalette& palette, const QColor& accent, const QColor& ink = kLightInk) {
    palette.setColor(QPalette::Highlight, accent);
    palette.setColor(QPalette::Accent, accent);
    palette.setColor(QPalette::HighlightedText, ink);
}

// WCAG relative luminance.
double Luminance(const QColor& color) {
    const auto channel = [](double value) {
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF()) + 0.0722 * channel(color.blueF());
}

struct Colors {
    bool own = false;
    bool overridden = false;
    // The user's accent over the theme's; invalid keeps the theme's.
    QColor accent;
    // The desktop's colors as the launcher shows them, from the last time the system palette was in view.
    std::optional<QPalette> desktop;
};

Colors& ColorState() {
    static Colors colors;
    return colors;
}

QPalette DesktopFrom(const QPalette& system) {
    const std::optional<QPalette> replaced = PaletteFor(QGuiApplication::styleHints()->colorScheme(), system);
    const QColor accent = AccentFor(system);
    if (!replaced && accent == system.color(QPalette::Highlight)) return system;
    QPalette palette = replaced.value_or(system);
    SetAccent(palette, accent);
    return palette;
}

QPalette ChosenPalette() {
    Colors& colors = ColorState();
    if (colors.overridden) {
        QGuiApplication::setPalette(QPalette());
        colors.overridden = false;
    }
    const QPalette system = QGuiApplication::palette();
    colors.desktop = DesktopFrom(system);
    QPalette chosen = colors.own ? NightcapPalette() : *colors.desktop;
    if (colors.accent.isValid()) SetAccent(chosen, colors.accent, InkOn(colors.accent));
    if (!colors.own && chosen == system) return system;
    colors.overridden = true;
    return chosen;
}

void ApplyColors() {
    QGuiApplication::setPalette(ChosenPalette());
    // QML's SystemPalette, which Kirigami's theme reads, only hears of a new palette through the style hints.
    QEvent changed(QEvent::ApplicationPaletteChange);
    QCoreApplication::sendEvent(QGuiApplication::styleHints(), &changed);
}

// A new accent reaches Qt as a ThemeChange to each window, with no color scheme change. Qt leaves a palette the
// launcher set alone, so the colors are chosen again from the desktop's new ones; once for all the windows.
class ThemeWatch : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::ThemeChange && !pending_) {
            pending_ = true;
            QTimer::singleShot(0, this, [this] {
                pending_ = false;
                ApplyColors();
            });
        }
        return QObject::eventFilter(watched, event);
    }

private:
    bool pending_ = false;
};

void FollowColorScheme(QGuiApplication& application) {
    ApplyColors();
    QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, &application, &ApplyColors);
    application.installEventFilter(new ThemeWatch(&application));
}

}

void ReportFirstFrame(QObject* root, const QElapsedTimer& started) {
    auto* window = qobject_cast<QQuickWindow*>(root);
    if (window == nullptr || qEnvironmentVariableIsEmpty("NIGHTCAP_UI_TIMING")) return;
    QObject::connect(
        window, &QQuickWindow::frameSwapped, window,
        [started] {
            std::fprintf(stderr, "[ui] first frame after %lld ms\n", static_cast<long long>(started.elapsed()));
        },
        static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::SingleShotConnection));
}

namespace {

// Whether Qt Quick's own pick on Linux, OpenGL, starts here.
bool GpuStarts() {
#if NIGHTCAP_UI_GPU_PROBE
    const std::unique_ptr<QOffscreenSurface> surface(QRhiGles2InitParams::newFallbackSurface());
    QRhiGles2InitParams params;
    params.fallbackSurface = surface.get();
    return QRhi::probe(QRhi::OpenGLES2, &params);
#else
    return false;
#endif
}

}

bool ChooseRenderer(bool gpu) {
    if (qEnvironmentVariableIsSet("QT_QUICK_BACKEND") || qEnvironmentVariableIsSet("QSG_RHI_BACKEND")) return true;
    const bool starts = gpu && GpuStarts();
    if (!starts) QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    return starts || !gpu;
}

void ChooseControlsStyle() {
    // Also over the desktop's pick: Kirigami follows the style's own colors (KDE's scheme under org.kde.breeze)
    // in place of the palette that carries the launcher theme's colors.
    if (qEnvironmentVariableIsSet("QT_QUICK_CONTROLS_STYLE")) return;
    QQuickStyle::setStyle(QStringLiteral("Fusion"));
}

bool WantsPortalTheme(std::string_view desktop, bool theme_chosen) {
    return !theme_chosen && desktop.find("KDE") == std::string_view::npos;
}

void ChoosePlatformTheme() {
    const QByteArray desktop = qgetenv("XDG_CURRENT_DESKTOP");
    if (WantsPortalTheme(std::string_view(desktop.constData(), static_cast<std::size_t>(desktop.size())),
                         qEnvironmentVariableIsSet("QT_QPA_PLATFORMTHEME"))) {
        qputenv("QT_QPA_PLATFORMTHEME", "xdgdesktopportal");
    }
}

QPalette BreezePalette(bool dark) {
    const QColor window = dark ? QColor(0x20, 0x23, 0x26) : QColor(0xef, 0xf0, 0xf1);
    const QColor base = dark ? QColor(0x1b, 0x1e, 0x20) : QColor(0xfc, 0xfc, 0xfc);
    const QColor button = dark ? QColor(0x2a, 0x2e, 0x32) : QColor(0xfc, 0xfc, 0xfc);
    const QColor text = dark ? QColor(0xfc, 0xfc, 0xfc) : QColor(0x23, 0x26, 0x29);
    QPalette palette(button);
    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::Base, base);
    palette.setColor(QPalette::AlternateBase, dark ? QColor(0x23, 0x26, 0x29) : QColor(0xf7, 0xf7, 0xf7));
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::PlaceholderText, dark ? QColor(0xa1, 0xa9, 0xb1) : QColor(0x70, 0x7d, 0x8a));
    palette.setColor(QPalette::Highlight, QColor(0x3d, 0xae, 0xe9));
    palette.setColor(QPalette::HighlightedText, QColor(0xfc, 0xfc, 0xfc));
    palette.setColor(QPalette::Link, dark ? QColor(0x1d, 0x99, 0xf3) : QColor(0x29, 0x80, 0xb9));
    return palette;
}

QPalette NightcapPalette() {
    // Near-black with a violet lean; the launcher lifts its bars and cards off this in two steps.
    const QColor window(0x12, 0x12, 0x1a);
    const QColor text(0xe6, 0xe6, 0xea);
    QPalette palette = BreezePalette(true);
    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::Base, window);
    palette.setColor(QPalette::AlternateBase, QColor(0x1c, 0x1b, 0x25));
    palette.setColor(QPalette::Button, QColor(0x26, 0x24, 0x2f));
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::PlaceholderText, QColor(0xa3, 0xa2, 0xad));
    SetAccent(palette, kNightcapAccent);
    return palette;
}

QColor InkOn(const QColor& accent) {
    const double light = (Luminance(kLightInk) + 0.05) / (Luminance(accent) + 0.05);
    const double dark = (Luminance(accent) + 0.05) / (Luminance(kDarkInk) + 0.05);
    return light >= dark ? kLightInk : kDarkInk;
}

void UseAccent(const QColor& accent) {
    Colors& colors = ColorState();
    if (colors.accent == accent) return;
    colors.accent = accent;
    ApplyColors();
}

void UseOwnColors(bool on) {
    Colors& colors = ColorState();
    if (colors.own == on) return;
    colors.own = on;
    ApplyColors();
}

QPalette DesktopPalette() {
    const Colors& colors = ColorState();
    return colors.desktop.value_or(DesktopFrom(QGuiApplication::palette()));
}

QColor AccentFor(const QPalette& system) {
    // Breeze, Qt's built-in palette and GNOME's default: what a desktop reports when nobody picked an accent.
    static constexpr QRgb kStock[] = {0x3daee9, 0x308cc6, 0x3584e4};
    const QColor highlight = system.color(QPalette::Highlight);
    return std::ranges::contains(kStock, highlight.rgb() & 0xffffffU) ? kNightcapAccent : highlight;
}

std::optional<QPalette> PaletteFor(Qt::ColorScheme scheme, const QPalette& current) {
    if (scheme == Qt::ColorScheme::Unknown) return std::nullopt;
    const bool dark = scheme == Qt::ColorScheme::Dark;
    if (IsDark(current) == dark) return std::nullopt;
    QPalette palette = BreezePalette(dark);
    SetAccent(palette, AccentFor(current));
    return palette;
}

void ApplyIdentity(QGuiApplication& application) {
    const QString id = QString::fromLatin1(platform::kApplicationId);
    QGuiApplication::setApplicationName(QStringLiteral("nightcap-launcher"));
    QGuiApplication::setApplicationVersion(QString::fromStdString(runtime::CurrentBuildInfo().version));
    QGuiApplication::setDesktopFileName(id);
    application.setWindowIcon(ThemeHoldsIcon(id) ? QIcon::fromTheme(id)
                                                 : QIcon(QStringLiteral(":/qt/qml/Nightcap/logo.svg")));
    ChooseControlsStyle();
    FollowColorScheme(application);
}

}
